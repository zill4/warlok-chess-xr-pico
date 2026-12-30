#include "xr/openxr_session.h"
#include "core/log.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#if defined(__ANDROID__)
#include <unistd.h>
#endif

namespace warlok::xr {

OpenXrSession::~OpenXrSession() {
    shutdown();
}

#if defined(__ANDROID__)

namespace {

glm::vec3 to_glm(const XrVector3f& v) { return {v.x, v.y, v.z}; }
glm::quat to_glm(const XrQuaternionf& q) { return glm::quat(q.w, q.x, q.y, q.z); }

glm::mat4 xr_create_projection_vulkan(const XrFovf& fov, float near_z, float far_z) {
    const float tan_l = std::tan(fov.angleLeft);
    const float tan_r = std::tan(fov.angleRight);
    const float tan_u = std::tan(fov.angleUp);
    const float tan_d = std::tan(fov.angleDown);
    const float w = tan_r - tan_l;
    const float h = tan_u - tan_d;

    glm::mat4 m(0.0f);
    m[0][0] = 2.0f / w;
    m[1][1] = -2.0f / h; // Vulkan Y-down clip space
    m[2][0] = (tan_r + tan_l) / w;
    m[2][1] = -(tan_u + tan_d) / h;
    m[2][2] = -far_z / (far_z - near_z);
    m[2][3] = -1.0f;
    m[3][2] = -(far_z * near_z) / (far_z - near_z);
    return m;
}


} // namespace

bool OpenXrSession::init_android(JavaVM* vm, jobject activity, render::VkContext& vk_ctx) {
    vk_ctx_ = &vk_ctx;
    if (!render::load_vulkan_loader()) {
        WARLOK_LOG_ERROR("OpenXrSession: failed to load Vulkan loader");
        return false;
    }

#if defined(WARLOK_PICO_OPENXR_SDK)
    WARLOK_LOG_INFO("WARLOK_XR_LOADER PICO OpenXR SDK 6.0.0 loader (libopenxr_loader.so)");
#else
    WARLOK_LOG_INFO("WARLOK_XR_LOADER Khronos Android OpenXR loader (libopenxr_loader.so)");
#endif
    // 1. Initialize Android OpenXR loader (PICO OpenXR SDK 6.0.0 loader on pico flavor; Khronos broker on galaxyxr/universal)
    PFN_xrInitializeLoaderKHR pfnInitLoader = nullptr;
    if (XR_SUCCEEDED(xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR",
                                           reinterpret_cast<PFN_xrVoidFunction*>(&pfnInitLoader))) && pfnInitLoader) {
        XrLoaderInitInfoAndroidKHR init_info{ XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR };
        init_info.applicationVM = vm;
        init_info.applicationContext = activity;
        XrResult lr = pfnInitLoader(reinterpret_cast<const XrLoaderInitInfoBaseHeaderKHR*>(&init_info));
        if (XR_FAILED(lr)) {
            WARLOK_LOG_ERROR("xrInitializeLoaderKHR failed: %d", static_cast<int>(lr));
            return false;
        }
    }

    // 2. Enumerate available OpenXR extensions
    uint32_t ext_count = 0;
    xrEnumerateInstanceExtensionProperties(nullptr, 0, &ext_count, nullptr);
    std::vector<XrExtensionProperties> exts(ext_count, { XR_TYPE_EXTENSION_PROPERTIES });
    xrEnumerateInstanceExtensionProperties(nullptr, ext_count, &ext_count, exts.data());
    auto has_ext = [&](const char* name) {
        for (const auto& e : exts) {
            if (std::strcmp(e.extensionName, name) == 0) return true;
        }
        return false;
    };

    // What this runtime offers, all of it, so a run on the PICO emulator or the headset says what PICO's runtime has (the
    // ones we ask for are logged as enabled below). A line per 1,500 characters.
    {
        std::string line;
        int n = 0;
        for (const auto& e : exts) {
            char item[160];
            std::snprintf(item, sizeof(item), "%s%s v%u", line.empty() ? "" : ", ", e.extensionName, e.extensionVersion);
            line += item;
            ++n;
            if (line.size() > 1500) { WARLOK_LOG_INFO("WARLOK_XR_SYSTEM runtime extensions (%d so far): %s", n, line.c_str()); line.clear(); }
        }
        WARLOK_LOG_INFO("WARLOK_XR_SYSTEM runtime extensions (%u in all): %s", ext_count, line.c_str());
        int pico_exts = 0;
        for (const auto& e : exts) {
            if (std::strncmp(e.extensionName, "XR_PICO_", 8) == 0 || std::strncmp(e.extensionName, "XR_BD_", 6) == 0) ++pico_exts;
        }
        WARLOK_LOG_INFO("WARLOK_XR_PICO_EXTS %d PICO/BD vendor extensions exposed by loader", pico_exts);
    }

    std::vector<const char*> enabled_exts;
    auto try_add = [&](const char* name) -> bool {
        if (has_ext(name)) {
            enabled_exts.push_back(name);
            return true;
        }
        return false;
    };

    if (!try_add(XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME) ||
        !try_add(XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME)) {
        WARLOK_LOG_ERROR("Missing required OpenXR Android / Vulkan2 extensions");
        return false;
    }
    has_hand_tracking_ = try_add(XR_EXT_HAND_TRACKING_EXTENSION_NAME);
    has_hand_interaction_ = try_add(XR_EXT_HAND_INTERACTION_EXTENSION_NAME);
    has_palm_pose_ = try_add(XR_EXT_PALM_POSE_EXTENSION_NAME);
    // PICO's own controller profiles (PICO's agent vault, PICO4UltraControllerProfile.md: pico4s_controller). Without it the
    // PICO runtime may bind none of the profiles below (playtest 27: no hand or controller tracked all session).
    has_bd_controller_ = try_add("XR_BD_controller_interaction");
    // PICO's newer headsets' own controller (the Swan lists it; the PICO 4 Ultra doesn't): bound beside the PICO 4 ones, so
    // whichever the runtime presents for the controllers in the player's hands has our bindings.
    has_bd_ultra_controller_ = try_add("XR_BD_ultra_controller_interaction");
    has_refresh_rate_ = try_add(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
    bool f1 = try_add(XR_FB_FOVEATION_EXTENSION_NAME);
    bool f2 = try_add(XR_FB_FOVEATION_CONFIGURATION_EXTENSION_NAME);
    bool f3 = try_add(XR_FB_FOVEATION_VULKAN_EXTENSION_NAME);
    bool f4 = try_add(XR_FB_SWAPCHAIN_UPDATE_STATE_EXTENSION_NAME);
    has_foveation_ = (f1 && f2 && f3 && f4);
    // Extra Vulkan create flags for the swapchain's images: how the eye images are made subsampled (create_swapchain).
    has_vk_swapchain_ci_ = try_add(XR_META_VULKAN_SWAPCHAIN_CREATE_INFO_EXTENSION_NAME);
    // Eye-tracked foveation is not used (it needs the eye-tracking permission, which is Justin's call); the extension is on
    // only so the log can say whether this runtime offers it to a Vulkan session (WARLOK_XR_FOVEATION eye-tracked).
    const bool has_eye_foveation_ext = try_add(XR_META_FOVEATION_EYE_TRACKED_EXTENSION_NAME);
    try_add("XR_ANDROID_performance_metrics");
    has_perf_metrics_ = try_add(XR_META_PERFORMANCE_METRICS_EXTENSION_NAME);
    // The runtime's own scheduling hints (docs/XR_PORT_AUDIT.md E9): Unreal's PICO build and Heavenly Hollow both ask.
    has_perf_settings_ = try_add(XR_EXT_PERFORMANCE_SETTINGS_EXTENSION_NAME);
    has_thread_settings_ = try_add(XR_KHR_ANDROID_THREAD_SETTINGS_EXTENSION_NAME);
    // The real floor (OpenXR 1.0 needs the extension for LOCAL_FLOOR; without it the space could not be made and the game
    // fell back to LOCAL with the floor guessed at 1.25 m under the eye, so a "real" table height was a guess). And whether
    // the headset is on a head (taken off vs the system menu).
    has_local_floor_ = try_add(XR_EXT_LOCAL_FLOOR_EXTENSION_NAME);
    has_user_presence_ = try_add(XR_EXT_USER_PRESENCE_EXTENSION_NAME);
    try_add(XR_KHR_COMPOSITION_LAYER_DEPTH_EXTENSION_NAME);

    // 3. Create XrInstance
    XrInstanceCreateInfoAndroidKHR android_ci{ XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR };
    android_ci.applicationVM = vm;
    android_ci.applicationActivity = activity;

    XrInstanceCreateInfo ici{ XR_TYPE_INSTANCE_CREATE_INFO };
    ici.next = &android_ci;
    std::strncpy(ici.applicationInfo.applicationName, "Warlok Chess XR", XR_MAX_APPLICATION_NAME_SIZE - 1);
    ici.applicationInfo.applicationVersion = 1;
    std::strncpy(ici.applicationInfo.engineName, "WarlokNativeEngine", XR_MAX_ENGINE_NAME_SIZE - 1);
    ici.applicationInfo.engineVersion = 1;
    ici.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    ici.enabledExtensionCount = static_cast<uint32_t>(enabled_exts.size());
    ici.enabledExtensionNames = enabled_exts.data();

    XrResult res = xrCreateInstance(&ici, &xr_instance_);
    if (XR_FAILED(res)) {
        WARLOK_LOG_ERROR("xrCreateInstance failed: %d", static_cast<int>(res));
        return false;
    }

    XrInstanceProperties ip{ XR_TYPE_INSTANCE_PROPERTIES };
    xrGetInstanceProperties(xr_instance_, &ip);
    runtime_name_ = ip.runtimeName;
    WARLOK_LOG_INFO("OpenXR runtime: %s (handTrack=%d, handInter=%d, palm=%d, fov=%d, rr=%d, picoCtrl=%d)",
                    runtime_name_.c_str(), has_hand_tracking_, has_hand_interaction_,
                    has_palm_pose_, has_foveation_, has_refresh_rate_, has_bd_controller_);

    {
        std::string on;
        for (const char* e : enabled_exts) { on += on.empty() ? "" : ", "; on += e; }
        WARLOK_LOG_INFO("WARLOK_XR_SYSTEM enabled: %s; runtime %s %u.%u.%u", on.c_str(), ip.runtimeName,
                        XR_VERSION_MAJOR(ip.runtimeVersion), XR_VERSION_MINOR(ip.runtimeVersion), XR_VERSION_PATCH(ip.runtimeVersion));
    }

    // 4. Get HMD System
    XrSystemGetInfo sgi{ XR_TYPE_SYSTEM_GET_INFO };
    sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (XR_FAILED(xrGetSystem(xr_instance_, &sgi, &xr_system_))) {
        WARLOK_LOG_ERROR("xrGetSystem failed");
        return false;
    }
    {
        XrSystemHandTrackingPropertiesEXT htp{ XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT };
        XrSystemProperties sp{ XR_TYPE_SYSTEM_PROPERTIES };
        if (has_hand_tracking_) sp.next = &htp;
        XrSystemFoveationEyeTrackedPropertiesMETA efp{ XR_TYPE_SYSTEM_FOVEATION_EYE_TRACKED_PROPERTIES_META };
        if (has_eye_foveation_ext) { efp.next = sp.next; sp.next = &efp; }
        if (XR_SUCCEEDED(xrGetSystemProperties(xr_instance_, xr_system_, &sp))) {
            WARLOK_LOG_INFO("WARLOK_XR_FOVEATION eye-tracked: XR_META_foveation_eye_tracked %d, supportsFoveationEyeTracked %d (asked only, not used)",
                            has_eye_foveation_ext ? 1 : 0, has_eye_foveation_ext ? (efp.supportsFoveationEyeTracked ? 1 : 0) : -1);
            WARLOK_LOG_INFO("WARLOK_XR_SYSTEM system '%s' vendor 0x%x: swapchains up to %ux%u, %u layers; tracking orientation %d position %d; "
                            "hand tracking %d", sp.systemName, sp.vendorId, sp.graphicsProperties.maxSwapchainImageWidth,
                            sp.graphicsProperties.maxSwapchainImageHeight, sp.graphicsProperties.maxLayerCount,
                            sp.trackingProperties.orientationTracking ? 1 : 0, sp.trackingProperties.positionTracking ? 1 : 0,
                            has_hand_tracking_ ? (htp.supportsHandTracking ? 1 : 0) : -1);
        }
    }

    // Check supported blend modes (passthrough via ALPHA_BLEND)
    uint32_t bm_count = 0;
    xrEnumerateEnvironmentBlendModes(xr_instance_, xr_system_, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &bm_count, nullptr);
    std::vector<XrEnvironmentBlendMode> bms(bm_count);
    xrEnumerateEnvironmentBlendModes(xr_instance_, xr_system_, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, bm_count, &bm_count, bms.data());
    std::string bm_names;
    for (auto bm : bms) {
        if (bm == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND) has_passthrough_ = true;
        bm_names += bm_names.empty() ? "" : ", ";
        bm_names += bm == XR_ENVIRONMENT_BLEND_MODE_OPAQUE ? "opaque" : bm == XR_ENVIRONMENT_BLEND_MODE_ADDITIVE ? "additive"
                  : bm == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND ? "alpha blend" : "other";
    }
    WARLOK_LOG_INFO("WARLOK_XR_SYSTEM environment blend modes (the runtime's first choice first): %s", bm_names.empty() ? "none" : bm_names.c_str());

    // 5. Create Vulkan Instance + Device through OpenXR Vulkan2
    PFN_xrGetVulkanGraphicsRequirements2KHR pfnGetVkReq2 = nullptr;
    PFN_xrCreateVulkanInstanceKHR pfnCreateVkInst = nullptr;
    PFN_xrGetVulkanGraphicsDevice2KHR pfnGetVkDev2 = nullptr;
    PFN_xrCreateVulkanDeviceKHR pfnCreateVkDev = nullptr;
    xrGetInstanceProcAddr(xr_instance_, "xrGetVulkanGraphicsRequirements2KHR", reinterpret_cast<PFN_xrVoidFunction*>(&pfnGetVkReq2));
    xrGetInstanceProcAddr(xr_instance_, "xrCreateVulkanInstanceKHR", reinterpret_cast<PFN_xrVoidFunction*>(&pfnCreateVkInst));
    xrGetInstanceProcAddr(xr_instance_, "xrGetVulkanGraphicsDevice2KHR", reinterpret_cast<PFN_xrVoidFunction*>(&pfnGetVkDev2));
    xrGetInstanceProcAddr(xr_instance_, "xrCreateVulkanDeviceKHR", reinterpret_cast<PFN_xrVoidFunction*>(&pfnCreateVkDev));

    XrGraphicsRequirementsVulkan2KHR vk_req{ XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR };
    if (XR_FAILED(pfnGetVkReq2(xr_instance_, xr_system_, &vk_req))) {
        WARLOK_LOG_ERROR("xrGetVulkanGraphicsRequirements2KHR failed");
        return false;
    }

    VkApplicationInfo app_info{};
    app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app_info.pApplicationName = "Warlok Chess XR";
    app_info.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    app_info.pEngineName = "WarlokNativeEngine";
    app_info.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    app_info.apiVersion = VK_API_VERSION_1_1;

    VkInstanceCreateInfo vk_ici{};
    vk_ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    vk_ici.pApplicationInfo = &app_info;

    XrVulkanInstanceCreateInfoKHR xvk_ici{ XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR };
    xvk_ici.systemId = xr_system_;
    xvk_ici.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    xvk_ici.vulkanCreateInfo = &vk_ici;

    VkResult vk_res = VK_SUCCESS;
    if (XR_FAILED(pfnCreateVkInst(xr_instance_, &xvk_ici, &vk_inst_, &vk_res)) || vk_res != VK_SUCCESS) {
        WARLOK_LOG_ERROR("xrCreateVulkanInstanceKHR failed: vk=%d", static_cast<int>(vk_res));
        return false;
    }
    volkLoadInstance(vk_inst_);

    XrVulkanGraphicsDeviceGetInfoKHR gdgi{ XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR };
    gdgi.systemId = xr_system_;
    gdgi.vulkanInstance = vk_inst_;
    if (XR_FAILED(pfnGetVkDev2(xr_instance_, &gdgi, &vk_phys_))) {
        WARLOK_LOG_ERROR("xrGetVulkanGraphicsDevice2KHR failed");
        return false;
    }

    uint32_t qcount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(vk_phys_, &qcount, nullptr);
    std::vector<VkQueueFamilyProperties> qprops(qcount);
    vkGetPhysicalDeviceQueueFamilyProperties(vk_phys_, &qcount, qprops.data());
    uint32_t gfx_qf = 0;
    for (uint32_t i = 0; i < qcount; ++i) {
        if (qprops[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { gfx_qf = i; break; }
    }

    // Check optional FDM extension for foveation on Adreno 740
    uint32_t dex_count = 0;
    vkEnumerateDeviceExtensionProperties(vk_phys_, nullptr, &dex_count, nullptr);
    std::vector<VkExtensionProperties> dex(dex_count);
    vkEnumerateDeviceExtensionProperties(vk_phys_, nullptr, &dex_count, dex.data());
    {
        // The GPU and its driver, and the device extensions that matter on a tile GPU in a headset (density maps for
        // foveation, Qualcomm's own, shading rate, multiview), so a run says what the headset's Vulkan offers.
        VkPhysicalDeviceProperties pp{};
        vkGetPhysicalDeviceProperties(vk_phys_, &pp);
        std::string notable;
        for (const auto& e : dex) {
            const std::string n = e.extensionName;
            if (n.find("density") != std::string::npos || n.find("QCOM") != std::string::npos || n.find("shading_rate") != std::string::npos ||
                n.find("multiview") != std::string::npos || n.find("subsampl") != std::string::npos || n.find("_tile") != std::string::npos) {
                notable += notable.empty() ? "" : ", ";
                notable += n;
            }
        }
        WARLOK_LOG_INFO("WARLOK_XR_SYSTEM GPU '%s' driver 0x%x, Vulkan %u.%u.%u, %u device extensions; of note: %s", pp.deviceName, pp.driverVersion,
                        VK_VERSION_MAJOR(pp.apiVersion), VK_VERSION_MINOR(pp.apiVersion), VK_VERSION_PATCH(pp.apiVersion), dex_count,
                        notable.empty() ? "none" : notable.c_str());
    }
    bool dev_has_fdm = false, dev_has_fdm2 = false;
    std::vector<const char*> dev_exts;
    for (const auto& e : dex) {
        if (std::strcmp(e.extensionName, VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME) == 0) {
            dev_has_fdm = true;
            dev_exts.push_back(VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME);
        }
        if (std::strcmp(e.extensionName, VK_EXT_FRAGMENT_DENSITY_MAP_2_EXTENSION_NAME) == 0) dev_has_fdm2 = true;
    }

    VkPhysicalDeviceMultiviewFeatures mv_feat{};
    mv_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES;
    mv_feat.multiview = VK_TRUE;

    // Foveation's density map: the extension alone doesn't turn its features on. Where the subsampled layout below isn't
    // taken, our attachments (the transient MSAA colour and depth, and the runtime's swapchain images) aren't subsampled, so
    // that path needs fragmentDensityMapNonSubsampledImages too.
    VkPhysicalDeviceFragmentDensityMapFeaturesEXT fdm_feat{};
    fdm_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT;
    if (dev_has_fdm) {
        VkPhysicalDeviceFragmentDensityMapFeaturesEXT q{};
        q.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT;
        VkPhysicalDeviceFeatures2 f2{};
        f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        f2.pNext = &q;
        vkGetPhysicalDeviceFeatures2(vk_phys_, &f2);
        fdm_device_ok_ = q.fragmentDensityMap && q.fragmentDensityMapNonSubsampledImages;

        // The subsampled layout (PICO's recommended one for Vulkan): the eye images and the pass's own attachments are made
        // with VK_IMAGE_CREATE_SUBSAMPLED_BIT_EXT, so the device may store the periphery at the density it was shaded at.
        // It needs the density-map feature (not the non-subsampled one), the runtime's extension that passes the flag to its
        // images, and a device that takes a two-layer view of a subsampled, sampled image: we view each eye image as a
        // two-layer array for multiview, and VUID-VkImageViewCreateInfo-image-03569 bounds that view's layerCount by
        // VK_EXT_fragment_density_map2's maxSubsampledArrayLayers. Of that extension's other limits: subsampledLoads says
        // whether loading a subsampled attachment resamples it (we clear or don't care, never load), and
        // subsampledCoarseReconstructionEarlyAccess and maxDescriptorSetSubsampledSamplers are about sampling one (we never
        // do: the compositor reads the eye images, not us). They are logged, not acted on.
        VkPhysicalDeviceFragmentDensityMapPropertiesEXT fp{};
        fp.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_PROPERTIES_EXT;
        VkPhysicalDeviceFragmentDensityMap2PropertiesEXT fp2{};
        fp2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_2_PROPERTIES_EXT;
        if (dev_has_fdm2) fp.pNext = &fp2;
        VkPhysicalDeviceProperties2 p2{};
        p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        p2.pNext = &fp;
        vkGetPhysicalDeviceProperties2(vk_phys_, &p2);
        const char* why_not = !has_foveation_ ? "the runtime lacks the XR_FB foveation extensions"
                            : !subsampled_allowed_ ? "switched off (FoveationSubsampled=0 or debug.warlok.foveation_subsampled=0)"
                            : !has_vk_swapchain_ci_ ? "the runtime lacks XR_META_vulkan_swapchain_create_info"
                            : !q.fragmentDensityMap ? "the device's fragmentDensityMap feature is off"
                            : !dev_has_fdm2 ? "the device lacks VK_EXT_fragment_density_map2 (no maxSubsampledArrayLayers to check)"
                            : fp2.maxSubsampledArrayLayers < 2 ? "maxSubsampledArrayLayers is under 2 (the eye images are two-layer arrays)"
                            : nullptr;
        subsampled_device_ok_ = (why_not == nullptr);
        char limits[320];
        std::snprintf(limits, sizeof(limits), "density texel %ux%u to %ux%u, invocations %d, dynamic %d; density_map2 %d: maxSubsampledArrayLayers %u, "
                      "subsampledLoads %d, subsampledCoarseReconstructionEarlyAccess %d, maxDescriptorSetSubsampledSamplers %u",
                      fp.minFragmentDensityTexelSize.width, fp.minFragmentDensityTexelSize.height, fp.maxFragmentDensityTexelSize.width,
                      fp.maxFragmentDensityTexelSize.height, fp.fragmentDensityInvocations ? 1 : 0, q.fragmentDensityMapDynamic ? 1 : 0,
                      dev_has_fdm2 ? 1 : 0, fp2.maxSubsampledArrayLayers, fp2.subsampledLoads ? 1 : 0,
                      fp2.subsampledCoarseReconstructionEarlyAccess ? 1 : 0, fp2.maxDescriptorSetSubsampledSamplers);
        subsampled_note_ = why_not ? why_not : limits;

        if (fdm_device_ok_ || subsampled_device_ok_) {
            fdm_feat.fragmentDensityMap = VK_TRUE;
            // Kept on where the device has it: the fallback (a swapchain that isn't subsampled) needs it.
            fdm_feat.fragmentDensityMapNonSubsampledImages = q.fragmentDensityMapNonSubsampledImages;
            mv_feat.pNext = &fdm_feat;
        }
        // The extension whose limit the subsampled layout was checked against, on with it.
        if (subsampled_device_ok_) dev_exts.push_back(VK_EXT_FRAGMENT_DENSITY_MAP_2_EXTENSION_NAME);
        WARLOK_LOG_INFO("WARLOK_XR_FOVEATION device: density map %d, non-subsampled images %d", q.fragmentDensityMap ? 1 : 0,
                        q.fragmentDensityMapNonSubsampledImages ? 1 : 0);
        WARLOK_LOG_INFO("WARLOK_XR_FOVEATION device limits: %s", limits);
    } else {
        subsampled_note_ = "the device lacks VK_EXT_fragment_density_map";
    }

    VkPhysicalDeviceFeatures avail_f{};
    vkGetPhysicalDeviceFeatures(vk_phys_, &avail_f);
    VkPhysicalDeviceFeatures en_f{};
    en_f.samplerAnisotropy = avail_f.samplerAnisotropy;
    en_f.textureCompressionASTC_LDR = avail_f.textureCompressionASTC_LDR;

    float qprio = 1.0f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = gfx_qf;
    qci.queueCount = 1;
    qci.pQueuePriorities = &qprio;

    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pNext = &mv_feat;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = static_cast<uint32_t>(dev_exts.size());
    dci.ppEnabledExtensionNames = dev_exts.data();
    dci.pEnabledFeatures = &en_f;

    XrVulkanDeviceCreateInfoKHR xvk_dci{ XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR };
    xvk_dci.systemId = xr_system_;
    xvk_dci.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    xvk_dci.vulkanPhysicalDevice = vk_phys_;
    xvk_dci.vulkanCreateInfo = &dci;

    if (XR_FAILED(pfnCreateVkDev(xr_instance_, &xvk_dci, &vk_dev_, &vk_res)) || vk_res != VK_SUCCESS) {
        WARLOK_LOG_ERROR("xrCreateVulkanDeviceKHR failed: vk=%d", static_cast<int>(vk_res));
        return false;
    }
    volkLoadDevice(vk_dev_);
    VkQueue gfx_q = VK_NULL_HANDLE;
    vkGetDeviceQueue(vk_dev_, gfx_qf, 0, &gfx_q);

    if (!vk_ctx_->init_external(vk_inst_, vk_phys_, vk_dev_, gfx_qf, gfx_q, dev_has_fdm)) {
        return false;
    }

    // 6. Create XrSession
    XrGraphicsBindingVulkan2KHR bind{ XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR };
    bind.instance = vk_inst_;
    bind.physicalDevice = vk_phys_;
    bind.device = vk_dev_;
    bind.queueFamilyIndex = gfx_qf;
    bind.queueIndex = 0;

    XrSessionCreateInfo sci{ XR_TYPE_SESSION_CREATE_INFO };
    sci.next = &bind;
    sci.systemId = xr_system_;
    if (XR_FAILED(xrCreateSession(xr_instance_, &sci, &xr_session_))) {
        WARLOK_LOG_ERROR("xrCreateSession failed");
        return false;
    }

    // 7. Create Reference Spaces (LOCAL_FLOOR preferred, LOCAL fallback)
    XrReferenceSpaceCreateInfo rsci{ XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
    rsci.poseInReferenceSpace.orientation = {0, 0, 0, 1};
    // The floor the player stands on: LOCAL_FLOOR (with its extension), else STAGE (the play area's floor), else LOCAL with
    // the floor guessed 1.25 m under the eye. The seat, the standing check and the kept table's height all measure from it.
    XrResult space_r = XR_ERROR_VALIDATION_FAILURE;
    const char* space_name = "none";
    if (has_local_floor_) {
        rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR;
        space_r = xrCreateReferenceSpace(xr_session_, &rsci, &app_space_);
        if (XR_SUCCEEDED(space_r)) { app_space_type_ = XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR; space_name = "LOCAL_FLOOR (the real floor)"; }
    }
    if (XR_FAILED(space_r)) {
        rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
        space_r = xrCreateReferenceSpace(xr_session_, &rsci, &app_space_);
        if (XR_SUCCEEDED(space_r)) { app_space_type_ = XR_REFERENCE_SPACE_TYPE_STAGE; space_name = "STAGE (the play area's floor)"; }
    }
    if (XR_FAILED(space_r)) {
        rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        rsci.poseInReferenceSpace.position = {0.0f, -1.25f, 0.0f};
        xrCreateReferenceSpace(xr_session_, &rsci, &app_space_);
        app_space_type_ = XR_REFERENCE_SPACE_TYPE_LOCAL;
        space_name = "LOCAL, the floor guessed 1.25 m under the eye (no floor space)";
    }
    WARLOK_LOG_INFO("WARLOK_XR_SYSTEM tracking space: %s", space_name);
    rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    rsci.poseInReferenceSpace.position = {0, 0, 0};
    xrCreateReferenceSpace(xr_session_, &rsci, &view_space_);

    // 8. Query extension functions (defer xrCreateHandTrackerEXT until Android runtime permission granted!)
    if (has_hand_tracking_) {
        xrGetInstanceProcAddr(xr_instance_, "xrCreateHandTrackerEXT", reinterpret_cast<PFN_xrVoidFunction*>(&pfnCreateHandTrackerEXT_));
        xrGetInstanceProcAddr(xr_instance_, "xrDestroyHandTrackerEXT", reinterpret_cast<PFN_xrVoidFunction*>(&pfnDestroyHandTrackerEXT_));
        xrGetInstanceProcAddr(xr_instance_, "xrLocateHandJointsEXT", reinterpret_cast<PFN_xrVoidFunction*>(&pfnLocateHandJointsEXT_));
    }
    if (has_refresh_rate_) {
        xrGetInstanceProcAddr(xr_instance_, "xrRequestDisplayRefreshRateFB", reinterpret_cast<PFN_xrVoidFunction*>(&pfnRequestDisplayRefreshRateFB_));
        xrGetInstanceProcAddr(xr_instance_, "xrGetDisplayRefreshRateFB", reinterpret_cast<PFN_xrVoidFunction*>(&pfnGetDisplayRefreshRateFB_));
        PFN_xrEnumerateDisplayRefreshRatesFB enum_rates = nullptr;
        xrGetInstanceProcAddr(xr_instance_, "xrEnumerateDisplayRefreshRatesFB", reinterpret_cast<PFN_xrVoidFunction*>(&enum_rates));
        if (enum_rates) {
            uint32_t n = 0;
            enum_rates(xr_session_, 0, &n, nullptr);
            std::vector<float> rates(n);
            if (n && XR_SUCCEEDED(enum_rates(xr_session_, n, &n, rates.data()))) {
                std::string r;
                for (float hz : rates) { char b[16]; std::snprintf(b, sizeof(b), "%s%.0f", r.empty() ? "" : ", ", hz); r += b; }
                float now = 0.0f;
                if (pfnGetDisplayRefreshRateFB_) pfnGetDisplayRefreshRateFB_(xr_session_, &now);
                WARLOK_LOG_INFO("WARLOK_XR_SYSTEM display refresh rates: %s Hz (now %.0f)", r.c_str(), now);
            }
        }
        set_refresh_rate(72.0f);
    }
    if (has_foveation_) {
        xrGetInstanceProcAddr(xr_instance_, "xrCreateFoveationProfileFB", reinterpret_cast<PFN_xrVoidFunction*>(&pfnCreateFoveationProfileFB_));
        xrGetInstanceProcAddr(xr_instance_, "xrDestroyFoveationProfileFB", reinterpret_cast<PFN_xrVoidFunction*>(&pfnDestroyFoveationProfileFB_));
        xrGetInstanceProcAddr(xr_instance_, "xrUpdateSwapchainFB", reinterpret_cast<PFN_xrVoidFunction*>(&pfnUpdateSwapchainFB_));
    }

    if (!create_actions()) return false;
    if (!create_swapchain()) return false;
    start_runtime_metrics();
    return true;
}

// The runtime's frame counters (XR_META_performance_metrics): the paths it has are listed once and switched on; then
// log_runtime_metrics reads them every 5 s. Nothing happens on a runtime without the extension.
void OpenXrSession::start_runtime_metrics() {
    if (!has_perf_metrics_) {
        WARLOK_LOG_INFO("WARLOK_XR_METRICS the runtime offers no frame counters (XR_META_performance_metrics is not listed)");
        return;
    }
    PFN_xrEnumeratePerformanceMetricsCounterPathsMETA enum_paths = nullptr;
    PFN_xrSetPerformanceMetricsStateMETA set_state = nullptr;
    xrGetInstanceProcAddr(xr_instance_, "xrEnumeratePerformanceMetricsCounterPathsMETA", reinterpret_cast<PFN_xrVoidFunction*>(&enum_paths));
    xrGetInstanceProcAddr(xr_instance_, "xrSetPerformanceMetricsStateMETA", reinterpret_cast<PFN_xrVoidFunction*>(&set_state));
    uint32_t n = 0;
    if (!enum_paths || !set_state || XR_FAILED(enum_paths(xr_instance_, 0, &n, nullptr)) || n == 0) { has_perf_metrics_ = false; return; }
    perf_metric_paths_.assign(n, XR_NULL_PATH);
    if (XR_FAILED(enum_paths(xr_instance_, n, &n, perf_metric_paths_.data()))) { has_perf_metrics_ = false; return; }
    perf_metric_paths_.resize(n);
    std::string all;
    for (XrPath p : perf_metric_paths_) {
        char name[XR_MAX_PATH_LENGTH] = { 0 };
        uint32_t len = 0;
        xrPathToString(xr_instance_, p, sizeof(name), &len, name);
        perf_metric_names_.emplace_back(name);
        all += all.empty() ? "" : ", ";
        all += name;
    }
    XrPerformanceMetricsStateMETA st{ XR_TYPE_PERFORMANCE_METRICS_STATE_META };
    st.enabled = XR_TRUE;
    const XrResult r = set_state(xr_session_, &st);
    if (XR_FAILED(r)) has_perf_metrics_ = false;
    WARLOK_LOG_INFO("WARLOK_XR_METRICS the runtime's counters (%d): %s", static_cast<int>(r), all.c_str());
}

void OpenXrSession::log_runtime_metrics(double now_sec) {
    if (!has_perf_metrics_ || now_sec < perf_metrics_next_sec_) return;
    perf_metrics_next_sec_ = now_sec + 5.0;
    static PFN_xrQueryPerformanceMetricsCounterMETA query = nullptr;
    if (!query) xrGetInstanceProcAddr(xr_instance_, "xrQueryPerformanceMetricsCounterMETA", reinterpret_cast<PFN_xrVoidFunction*>(&query));
    if (!query) { has_perf_metrics_ = false; return; }
    std::string line;
    for (size_t i = 0; i < perf_metric_paths_.size(); ++i) {
        XrPerformanceMetricsCounterMETA c{ XR_TYPE_PERFORMANCE_METRICS_COUNTER_META };
        if (XR_FAILED(query(xr_session_, perf_metric_paths_[i], &c))) continue;
        char v[160];
        if (c.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_FLOAT_VALUE_VALID_BIT_META) {
            std::snprintf(v, sizeof(v), "%s%s=%.2f", line.empty() ? "" : ", ", perf_metric_names_[i].c_str(), c.floatValue);
        } else if (c.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_UINT_VALUE_VALID_BIT_META) {
            std::snprintf(v, sizeof(v), "%s%s=%u", line.empty() ? "" : ", ", perf_metric_names_[i].c_str(), c.uintValue);
        } else {
            continue;
        }
        line += v;
    }
    if (!line.empty()) WARLOK_LOG_INFO("WARLOK_XR_METRICS %s", line.c_str());
}

bool OpenXrSession::create_actions() {
    XrActionSetCreateInfo asci{ XR_TYPE_ACTION_SET_CREATE_INFO };
    std::strcpy(asci.actionSetName, "warlok_gameplay");
    std::strcpy(asci.localizedActionSetName, "Warlok Gameplay");
    if (XR_FAILED(xrCreateActionSet(xr_instance_, &asci, &action_set_))) return false;

    xrStringToPath(xr_instance_, "/user/hand/left", &hand_paths_[0]);
    xrStringToPath(xr_instance_, "/user/hand/right", &hand_paths_[1]);

    auto make_act = [&](const char* name, XrActionType type, XrAction& out) {
        XrActionCreateInfo aci{ XR_TYPE_ACTION_CREATE_INFO };
        aci.actionType = type;
        std::strcpy(aci.actionName, name);
        std::strcpy(aci.localizedActionName, name);
        aci.countSubactionPaths = 2;
        aci.subactionPaths = hand_paths_;
        return XR_SUCCEEDED(xrCreateAction(action_set_, &aci, &out));
    };

    make_act("aim_pose", XR_ACTION_TYPE_POSE_INPUT, act_aim_pose_);
    make_act("grip_pose", XR_ACTION_TYPE_POSE_INPUT, act_grip_pose_);
    make_act("pinch", XR_ACTION_TYPE_FLOAT_INPUT, act_pinch_);
    make_act("grasp", XR_ACTION_TYPE_FLOAT_INPUT, act_grasp_);
    make_act("menu", XR_ACTION_TYPE_BOOLEAN_INPUT, act_menu_);
    make_act("secondary", XR_ACTION_TYPE_BOOLEAN_INPUT, act_secondary_);
    make_act("primary", XR_ACTION_TYPE_BOOLEAN_INPUT, act_primary_);   // A / X: IA_XR_EndTurn (Tools/setup_xr_content.py:29)
    make_act("haptic", XR_ACTION_TYPE_VIBRATION_OUTPUT, act_haptic_);

    auto suggest = [&](const char* profile, const std::vector<std::pair<XrAction, const char*>>& pairs) {
        XrPath prof_path = XR_NULL_PATH;
        if (XR_FAILED(xrStringToPath(xr_instance_, profile, &prof_path))) return;
        std::vector<XrActionSuggestedBinding> binds;
        for (const auto& kv : pairs) {
            XrPath bp = XR_NULL_PATH;
            if (XR_SUCCEEDED(xrStringToPath(xr_instance_, kv.second, &bp))) {
                binds.push_back({ kv.first, bp });
            }
        }
        XrInteractionProfileSuggestedBinding sb{ XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING };
        sb.interactionProfile = prof_path;
        sb.countSuggestedBindings = static_cast<uint32_t>(binds.size());
        sb.suggestedBindings = binds.data();
        const XrResult r = xrSuggestInteractionProfileBindings(xr_instance_, &sb);
        WARLOK_LOG_INFO("WARLOK_XR_INPUT bindings %s: %s (%d)", profile, XR_SUCCEEDED(r) ? "accepted" : "refused", static_cast<int>(r));
    };

    // 1. Khronos Hand Interaction (Galaxy XR + PICO hands!)
    if (has_hand_interaction_) {
        suggest("/interaction_profiles/ext/hand_interaction_ext", {
            {act_aim_pose_,  "/user/hand/left/input/aim/pose"},
            {act_aim_pose_,  "/user/hand/right/input/aim/pose"},
            {act_grip_pose_, "/user/hand/left/input/grip/pose"},
            {act_grip_pose_, "/user/hand/right/input/grip/pose"},
            {act_pinch_,     "/user/hand/left/input/pinch_ext/value"},
            {act_pinch_,     "/user/hand/right/input/pinch_ext/value"},
            {act_grasp_,     "/user/hand/left/input/grasp_ext/value"},
            {act_grasp_,     "/user/hand/right/input/grasp_ext/value"},
        });
    }
    // 2. PICO 4 Ultra and PICO 4 controllers (XR_BD_controller_interaction): trigger pinches, squeeze grasps.
    if (has_bd_controller_) {
        for (const char* prof : { "/interaction_profiles/bytedance/pico4s_controller", "/interaction_profiles/bytedance/pico4_controller" }) {
            suggest(prof, {
                {act_aim_pose_,  "/user/hand/left/input/aim/pose"},
                {act_aim_pose_,  "/user/hand/right/input/aim/pose"},
                {act_grip_pose_, "/user/hand/left/input/grip/pose"},
                {act_grip_pose_, "/user/hand/right/input/grip/pose"},
                {act_pinch_,     "/user/hand/left/input/trigger/value"},
                {act_pinch_,     "/user/hand/right/input/trigger/value"},
                {act_grasp_,     "/user/hand/left/input/squeeze/value"},
                {act_grasp_,     "/user/hand/right/input/squeeze/value"},
                {act_menu_,      "/user/hand/left/input/menu/click"},
                {act_secondary_, "/user/hand/right/input/b/click"},
                {act_secondary_, "/user/hand/left/input/y/click"},
                {act_primary_,   "/user/hand/right/input/a/click"},
                {act_primary_,   "/user/hand/left/input/x/click"},
                {act_haptic_,    "/user/hand/left/output/haptic"},
                {act_haptic_,    "/user/hand/right/output/haptic"},
            });
        }
    }
    // 2b. PICO's Ultra controller (XR_BD_ultra_controller_interaction; Khronos registry, the PICO Ultra Controller profile).
    if (has_bd_ultra_controller_) {
        suggest("/interaction_profiles/bytedance/pico_ultra_controller_bd", {
            {act_aim_pose_,  "/user/hand/left/input/aim/pose"},
            {act_aim_pose_,  "/user/hand/right/input/aim/pose"},
            {act_grip_pose_, "/user/hand/left/input/grip/pose"},
            {act_grip_pose_, "/user/hand/right/input/grip/pose"},
            {act_pinch_,     "/user/hand/left/input/trigger/value"},
            {act_pinch_,     "/user/hand/right/input/trigger/value"},
            {act_grasp_,     "/user/hand/left/input/squeeze/value"},
            {act_grasp_,     "/user/hand/right/input/squeeze/value"},
            {act_menu_,      "/user/hand/left/input/menu/click"},
            {act_secondary_, "/user/hand/right/input/b/click"},
            {act_secondary_, "/user/hand/left/input/y/click"},
            {act_primary_,   "/user/hand/right/input/a/click"},
            {act_primary_,   "/user/hand/left/input/x/click"},
            {act_haptic_,    "/user/hand/left/output/haptic"},
            {act_haptic_,    "/user/hand/right/output/haptic"},
        });
    }
    // 3. Touch controllers (other runtimes; PICO's runtime may also accept it)
    suggest("/interaction_profiles/oculus/touch_controller", {
        {act_aim_pose_,  "/user/hand/left/input/aim/pose"},
        {act_aim_pose_,  "/user/hand/right/input/aim/pose"},
        {act_grip_pose_, "/user/hand/left/input/grip/pose"},
        {act_grip_pose_, "/user/hand/right/input/grip/pose"},
        {act_pinch_,     "/user/hand/left/input/trigger/value"},
        {act_pinch_,     "/user/hand/right/input/trigger/value"},
        {act_grasp_,     "/user/hand/left/input/squeeze/value"},
        {act_grasp_,     "/user/hand/right/input/squeeze/value"},
        {act_menu_,      "/user/hand/left/input/menu/click"},
        {act_secondary_, "/user/hand/right/input/b/click"},
        {act_secondary_, "/user/hand/left/input/y/click"},
        {act_primary_,   "/user/hand/right/input/a/click"},
        {act_primary_,   "/user/hand/left/input/x/click"},
        {act_haptic_,    "/user/hand/left/output/haptic"},
        {act_haptic_,    "/user/hand/right/output/haptic"},
    });
    // 4. Universal Simple Controller fallback
    suggest("/interaction_profiles/khr/simple_controller", {
        {act_aim_pose_,  "/user/hand/left/input/aim/pose"},
        {act_aim_pose_,  "/user/hand/right/input/aim/pose"},
        {act_grip_pose_, "/user/hand/left/input/grip/pose"},
        {act_grip_pose_, "/user/hand/right/input/grip/pose"},
        {act_pinch_,     "/user/hand/left/input/select/click"},
        {act_pinch_,     "/user/hand/right/input/select/click"},
        {act_menu_,      "/user/hand/left/input/menu/click"},
        {act_haptic_,    "/user/hand/left/output/haptic"},
        {act_haptic_,    "/user/hand/right/output/haptic"},
    });

    XrSessionActionSetsAttachInfo attach{ XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO };
    attach.countActionSets = 1;
    attach.actionSets = &action_set_;
    xrAttachSessionActionSets(xr_session_, &attach);

    for (int h = 0; h < 2; ++h) {
        XrActionSpaceCreateInfo sp{ XR_TYPE_ACTION_SPACE_CREATE_INFO };
        sp.subactionPath = hand_paths_[h];
        sp.poseInActionSpace.orientation = {0, 0, 0, 1};
        sp.action = act_aim_pose_;
        xrCreateActionSpace(xr_session_, &sp, &aim_spaces_[h]);
        sp.action = act_grip_pose_;
        xrCreateActionSpace(xr_session_, &sp, &grip_spaces_[h]);
    }
    return true;
}

bool OpenXrSession::create_swapchain() {
    uint32_t vc_count = 0;
    xrEnumerateViewConfigurationViews(xr_instance_, xr_system_, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &vc_count, nullptr);
    std::vector<XrViewConfigurationView> vviews(vc_count, { XR_TYPE_VIEW_CONFIGURATION_VIEW });
    xrEnumerateViewConfigurationViews(xr_instance_, xr_system_, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, vc_count, &vc_count, vviews.data());
    if (vc_count >= 2) {
        // Keep full recommended resolution (AGENTS.md: never silently drop asset/render quality!)
        eye_w_ = vviews[0].recommendedImageRectWidth;
        eye_h_ = vviews[0].recommendedImageRectHeight;
    }
    if (vc_count >= 1) {
        WARLOK_LOG_INFO("WARLOK_XR_SYSTEM eye buffers: recommended %ux%u (%u samples), at most %ux%u (%u samples)",
                        vviews[0].recommendedImageRectWidth, vviews[0].recommendedImageRectHeight, vviews[0].recommendedSwapchainSampleCount,
                        vviews[0].maxImageRectWidth, vviews[0].maxImageRectHeight, vviews[0].maxSwapchainSampleCount);
    }

    uint32_t fmt_count = 0;
    xrEnumerateSwapchainFormats(xr_session_, 0, &fmt_count, nullptr);
    std::vector<int64_t> fmts(fmt_count);
    xrEnumerateSwapchainFormats(xr_session_, fmt_count, &fmt_count, fmts.data());
    color_fmt_ = VK_FORMAT_R8G8B8A8_SRGB;
    for (int64_t f : fmts) {
        if (f == VK_FORMAT_R8G8B8A8_SRGB || f == VK_FORMAT_B8G8R8A8_SRGB) {
            color_fmt_ = static_cast<VkFormat>(f);
            break;
        }
    }

    XrSwapchainCreateInfoFoveationFB fov_ci{ XR_TYPE_SWAPCHAIN_CREATE_INFO_FOVEATION_FB };
    fov_ci.flags = XR_SWAPCHAIN_CREATE_FOVEATION_FRAGMENT_DENSITY_MAP_BIT_FB;

    XrSwapchainCreateInfo sci{ XR_TYPE_SWAPCHAIN_CREATE_INFO };
    const bool want_fdm = has_foveation_ && vk_ctx_->supports_fdm() && fdm_device_ok_;
    sci.next = want_fdm ? &fov_ci : nullptr;
    swapchain_fdm_ = false;
    swapchain_subsampled_ = false;
    sci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    sci.format = static_cast<int64_t>(color_fmt_);
    sci.sampleCount = 1; // Resolved from 2x transient MSAA inside Vulkan multiview pass
    sci.width = eye_w_;
    sci.height = eye_h_;
    sci.faceCount = 1;
    sci.arraySize = 2;   // Stereo multiview 2-layer array
    sci.mipCount = 1;

    // The subsampled layout first, where the device allows it (init_android's device block) and the renderer's own
    // attachments can be subsampled at its sample count: the density-map swapchain as below, with the extra Vulkan create
    // flag passed through XR_META_vulkan_swapchain_create_info (the app must have the flag's Vulkan extension,
    // VK_EXT_fragment_density_map, on its device: it is; a runtime that can't do the flag returns
    // XR_ERROR_FEATURE_UNSUPPORTED). Refused, or without density maps, it falls back to the swapchain as it was made before.
    bool made = false;
    XrVulkanSwapchainCreateInfoMETA sub_ci{ XR_TYPE_VULKAN_SWAPCHAIN_CREATE_INFO_META };
    sub_ci.additionalCreateFlags = VK_IMAGE_CREATE_SUBSAMPLED_BIT_EXT;
    if (subsampled_device_ok_ && !render::Renderer::subsampled_targets_supported(vk_phys_, color_fmt_, eye_w_, eye_h_, 2, eye_samples_)) {
        subsampled_device_ok_ = false;
        subsampled_note_ = "the device can't make the pass's depth or MSAA colour as subsampled images";
    }
    if (subsampled_device_ok_) {
        fov_ci.next = &sub_ci;
        sci.next = &fov_ci;
        const XrResult sr = xrCreateSwapchain(xr_session_, &sci, &swapchain_);
        if (XR_SUCCEEDED(sr)) {
            made = true;
            swapchain_fdm_ = true;
            swapchain_subsampled_ = true;
        } else {
            subsampled_device_ok_ = false;
            char why[96];
            std::snprintf(why, sizeof(why), "the runtime refused a subsampled swapchain (%d)", static_cast<int>(sr));
            subsampled_note_ = why;
            swapchain_ = XR_NULL_HANDLE;
            fov_ci.next = nullptr;
            sci.next = want_fdm ? &fov_ci : nullptr;
        }
    }
    if (!made) {
        if (XR_FAILED(xrCreateSwapchain(xr_session_, &sci, &swapchain_))) {
            // Retry without foveation extension chain if runtime rejected FDM flag
            sci.next = nullptr;
            if (XR_FAILED(xrCreateSwapchain(xr_session_, &sci, &swapchain_))) {
                WARLOK_LOG_ERROR("xrCreateSwapchain failed");
                return false;
            }
            WARLOK_LOG_WARN("WARLOK_XR_FOVEATION the runtime refused a density-map swapchain: no foveation");
        } else if (want_fdm) {
            swapchain_fdm_ = true;
        }
    }

    uint32_t img_count = 0;
    xrEnumerateSwapchainImages(swapchain_, 0, &img_count, nullptr);
    std::vector<XrSwapchainImageVulkan2KHR> xr_imgs(img_count, { XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR });
    // Each image's density map (XR_FB_foveation_vulkan), the main pass's last attachment (Renderer::set_fragment_density_map).
    std::vector<XrSwapchainImageFoveationVulkanFB> fov_imgs(img_count, { XR_TYPE_SWAPCHAIN_IMAGE_FOVEATION_VULKAN_FB });
    if (swapchain_fdm_) for (uint32_t i = 0; i < img_count; ++i) xr_imgs[i].next = &fov_imgs[i];
    xrEnumerateSwapchainImages(swapchain_, img_count, &img_count,
                               reinterpret_cast<XrSwapchainImageBaseHeader*>(xr_imgs.data()));
    if (swapchain_fdm_) {
        fdm_views_.assign(img_count, VK_NULL_HANDLE);
        for (uint32_t i = 0; i < img_count && swapchain_fdm_; ++i) {
            if (fov_imgs[i].image == VK_NULL_HANDLE) { swapchain_fdm_ = false; break; }
            VkImageViewCreateInfo fv{};
            fv.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            fv.image = fov_imgs[i].image;
            fv.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            fv.format = VK_FORMAT_R8G8_UNORM;
            fv.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            fv.subresourceRange.levelCount = 1;
            fv.subresourceRange.layerCount = 2;
            if (vkCreateImageView(vk_dev_, &fv, nullptr, &fdm_views_[i]) != VK_SUCCESS) swapchain_fdm_ = false;
        }
        if (swapchain_fdm_) {
            WARLOK_LOG_INFO("WARLOK_XR_FOVEATION density maps %ux%u for %u images", fov_imgs[0].width, fov_imgs[0].height, img_count);
            set_foveation_level(3);   // Unreal's PICO profile: xr.OpenXRFBFoveationLevel 3, dynamic
        } else if (swapchain_subsampled_) {
            // Subsampled images without a density map to write them by are no use: this swapchain goes, and the one made
            // before this layout was tried is made instead (once: the layout is off for the second go).
            for (VkImageView v : fdm_views_) if (v) vkDestroyImageView(vk_dev_, v, nullptr);
            fdm_views_.clear();
            xrDestroySwapchain(swapchain_);
            swapchain_ = XR_NULL_HANDLE;
            subsampled_device_ok_ = false;
            subsampled_note_ = "the subsampled swapchain gave no density maps";
            return create_swapchain();
        } else {
            WARLOK_LOG_WARN("WARLOK_XR_FOVEATION the swapchain gave no density maps: no foveation");
        }
    }
    if (swapchain_subsampled_) {
        WARLOK_LOG_INFO("WARLOK_XR_FOVEATION subsampled: on (XR_META_vulkan_swapchain_create_info, VK_IMAGE_CREATE_SUBSAMPLED_BIT_EXT; %s; "
                        "the pass's depth and %dx colour subsampled too)", subsampled_note_.c_str(), static_cast<int>(eye_samples_));
    } else {
        WARLOK_LOG_INFO("WARLOK_XR_FOVEATION subsampled: off, %s; the swapchain is as before (density maps %d)",
                        subsampled_note_.empty() ? "not tried" : subsampled_note_.c_str(), swapchain_fdm_ ? 1 : 0);
    }

    sc_images_.resize(img_count);
    sc_views_.resize(img_count);
    for (uint32_t i = 0; i < img_count; ++i) {
        sc_images_[i] = xr_imgs[i].image;
        VkImageViewCreateInfo ivci{};
        ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivci.image = sc_images_[i];
        ivci.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        ivci.format = color_fmt_;
        ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ivci.subresourceRange.levelCount = 1;
        ivci.subresourceRange.layerCount = 2;
        vkCreateImageView(vk_dev_, &ivci, nullptr, &sc_views_[i]);
    }
    WARLOK_LOG_INFO("OpenXR multiview swapchain ready: %ux%u x2 layers (%u images)", eye_w_, eye_h_, img_count);
    return true;
}

// Ask the runtime to hold the CPU and GPU at their sustained-high levels, and tell it which thread draws the frames, each
// time a session begins (the runtime drops both when the session ends). Without them PICO scheduled the frame thread as
// ordinary work: playtest 27's fourth session had whole seconds at 2 to 16 fps with 50 to 81 ms CPU frames.
// Heavenly Hollow's main_android.cpp:776-820 is the model; Unreal's PICO build set the levels too.
void OpenXrSession::apply_runtime_hints() {
    if (has_perf_settings_) {
        PFN_xrPerfSettingsSetPerformanceLevelEXT set_level = nullptr;
        xrGetInstanceProcAddr(xr_instance_, "xrPerfSettingsSetPerformanceLevelEXT", reinterpret_cast<PFN_xrVoidFunction*>(&set_level));
        if (set_level) {
            const XrResult c = set_level(xr_session_, XR_PERF_SETTINGS_DOMAIN_CPU_EXT, XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT);
            const XrResult g = set_level(xr_session_, XR_PERF_SETTINGS_DOMAIN_GPU_EXT, XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT);
            WARLOK_LOG_INFO("WARLOK_XR_PERF sustained-high levels asked: CPU %s, GPU %s", XR_SUCCEEDED(c) ? "ok" : "refused",
                            XR_SUCCEEDED(g) ? "ok" : "refused");
        }
    } else {
        WARLOK_LOG_INFO("WARLOK_XR_PERF the runtime has no XR_EXT_performance_settings");
    }
    if (has_thread_settings_) {
        PFN_xrSetAndroidApplicationThreadKHR set_thread = nullptr;
        xrGetInstanceProcAddr(xr_instance_, "xrSetAndroidApplicationThreadKHR", reinterpret_cast<PFN_xrVoidFunction*>(&set_thread));
        if (set_thread) {
            // poll_events runs on the frame thread, which simulates, records and submits: the renderer's main thread.
            const XrResult r = set_thread(xr_session_, XR_ANDROID_THREAD_TYPE_RENDERER_MAIN_KHR, static_cast<uint32_t>(gettid()));
            WARLOK_LOG_INFO("WARLOK_XR_PERF frame thread %d registered as the renderer's main thread: %s", static_cast<int>(gettid()),
                            XR_SUCCEEDED(r) ? "ok" : "refused");
        }
    } else {
        WARLOK_LOG_INFO("WARLOK_XR_PERF the runtime has no XR_KHR_android_thread_settings");
    }
}

// A worker thread of ours (loads, page painting): tells the runtime it is application work, not the frame thread.
void OpenXrSession::register_worker_thread() {
    if (!has_thread_settings_ || !session_running_) return;
    PFN_xrSetAndroidApplicationThreadKHR set_thread = nullptr;
    xrGetInstanceProcAddr(xr_instance_, "xrSetAndroidApplicationThreadKHR", reinterpret_cast<PFN_xrVoidFunction*>(&set_thread));
    if (set_thread) set_thread(xr_session_, XR_ANDROID_THREAD_TYPE_APPLICATION_WORKER_KHR, static_cast<uint32_t>(gettid()));
}

bool OpenXrSession::poll_events(bool& quit_requested) {
    XrEventDataBuffer ev{ XR_TYPE_EVENT_DATA_BUFFER };
    while (xrPollEvent(xr_instance_, &ev) == XR_SUCCESS) {
        if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            const auto* sc = reinterpret_cast<const XrEventDataSessionStateChanged*>(&ev);
            if (sc->state == XR_SESSION_STATE_FOCUSED && session_state_ != XR_SESSION_STATE_FOCUSED && seated_ && !head_settle_.waiting) {
                // In front again (Unreal's ReArm on ApplicationHasEnteredForeground, WarlokXRPlayerController.cpp:614-621).
                head_settle_.begin();
                WARLOK_LOG_INFO("WARLOK_XR_RECENTER armed (in front again): the kept seat, once the head has settled");
            }
            if (sc->state == XR_SESSION_STATE_FOCUSED && session_state_ != XR_SESSION_STATE_FOCUSED && session_running_) {
                // Back in front (the system menu closed, the headset put back on): the runtime may have gone back to its own
                // refresh rate and levels (Unreal re-asks then: WarlokXRPlayerController.cpp:624-631).
                set_refresh_rate(refresh_hz_);
                apply_runtime_hints();
            }
            {
                // Every state the runtime moves the session through (screen off and on, the system menu, the headset off): the
                // release review's evidence for PICO's resume rules (PXRC R4001-R4002).
                static const char* kNames[] = { "UNKNOWN", "IDLE", "READY", "SYNCHRONIZED", "VISIBLE", "FOCUSED", "STOPPING",
                                                "LOSS_PENDING", "EXITING" };
                const int si = static_cast<int>(sc->state);
                WARLOK_LOG_INFO("WARLOK_XR_SESSION %s", si >= 0 && si <= 8 ? kNames[si] : "?");
            }
            if ((sc->state == XR_SESSION_STATE_FOCUSED) != (session_state_ == XR_SESSION_STATE_FOCUSED)) {
                WARLOK_LOG_INFO("WARLOK_XR_FOCUS %s", sc->state == XR_SESSION_STATE_FOCUSED
                                    ? "the game has input again"
                                    : "the game lost input (the system menu, a dialog, or the headset taken off): paused, hands ignored");
            }
            session_state_ = sc->state;
            if (session_state_ == XR_SESSION_STATE_READY) {
                XrSessionBeginInfo bi{ XR_TYPE_SESSION_BEGIN_INFO };
                bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                if (XR_SUCCEEDED(xrBeginSession(xr_session_, &bi))) {
                    session_running_ = true;
                    apply_runtime_hints();
                }
            } else if (session_state_ == XR_SESSION_STATE_STOPPING) {
                xrEndSession(xr_session_);
                session_running_ = false;
            } else if (session_state_ == XR_SESSION_STATE_EXITING || session_state_ == XR_SESSION_STATE_LOSS_PENDING) {
                quit_requested = true;
                session_running_ = false;
            }
        } else if (ev.type == XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED) {
            // Which controller or hand profile the runtime picked for each hand (none = nothing bound: no input).
            for (int h = 0; h < 2; ++h) {
                XrInteractionProfileState ps{ XR_TYPE_INTERACTION_PROFILE_STATE };
                if (XR_SUCCEEDED(xrGetCurrentInteractionProfile(xr_session_, hand_paths_[h], &ps))) {
                    char buf[XR_MAX_PATH_LENGTH] = "none";
                    uint32_t n = 0;
                    if (ps.interactionProfile != XR_NULL_PATH) xrPathToString(xr_instance_, ps.interactionProfile, sizeof(buf), &n, buf);
                    WARLOK_LOG_INFO("WARLOK_XR_INPUT %s hand profile: %s", h == 0 ? "left" : "right", buf);
                    controller_in_hand_[h] = std::strstr(buf, "controller") != nullptr;
                }
            }
        } else if (ev.type == XR_TYPE_EVENT_DATA_USER_PRESENCE_CHANGED_EXT) {
            const auto* up = reinterpret_cast<const XrEventDataUserPresenceChangedEXT*>(&ev);
            const bool was_present = user_present_;
            user_present_ = up->isUserPresent == XR_TRUE;
            WARLOK_LOG_INFO("WARLOK_XR_FOCUS headset %s", user_present_ ? "on a head" : "taken off");
            if (user_present_ && !was_present && seated_ && !head_settle_.waiting) {
                // Put on again (Unreal's ReArm on VRHeadsetPutOnHead, WarlokXRPlayerController.cpp:622).
                head_settle_.begin();
                WARLOK_LOG_INFO("WARLOK_XR_RECENTER armed (headset back on): the kept seat, once the head has settled");
            }
        } else if (ev.type == XR_TYPE_EVENT_DATA_PERF_SETTINGS_EXT) {
            // The runtime's own warnings (PICO documents no other thermal signal): compositing, rendering or heat going from
            // normal to warning to impaired, on the CPU or the GPU.
            const auto* pe = reinterpret_cast<const XrEventDataPerfSettingsEXT*>(&ev);
            auto level = [](XrPerfSettingsNotificationLevelEXT l) {
                return l == XR_PERF_SETTINGS_NOTIF_LEVEL_NORMAL_EXT ? "normal" : l == XR_PERF_SETTINGS_NOTIF_LEVEL_WARNING_EXT ? "WARNING" : "IMPAIRED";
            };
            const char* sub = pe->subDomain == XR_PERF_SETTINGS_SUB_DOMAIN_COMPOSITING_EXT ? "compositing"
                            : pe->subDomain == XR_PERF_SETTINGS_SUB_DOMAIN_RENDERING_EXT ? "rendering" : "thermal";
            WARLOK_LOG_WARN("WARLOK_XR_PERF the runtime says %s %s: %s -> %s", pe->domain == XR_PERF_SETTINGS_DOMAIN_CPU_EXT ? "CPU" : "GPU", sub,
                            level(pe->fromLevel), level(pe->toLevel));
        } else if (ev.type == XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB) {
            const auto* rr = reinterpret_cast<const XrEventDataDisplayRefreshRateChangedFB*>(&ev);
            WARLOK_LOG_INFO("WARLOK_XR_PERF display refresh rate %.0f -> %.0f Hz", rr->fromDisplayRefreshRate, rr->toDisplayRefreshRate);
        } else if (ev.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
            // The headset's own recenter (also sent at session start on some runtimes): the runtime re-aims its space
            // at the player, so drop our turn and seat again once the change takes effect
            // (WarlokXRPlayerController.cpp:633-639, Recenter(false, true)).
            const auto* rc = reinterpret_cast<const XrEventDataReferenceSpaceChangePending*>(&ev);
            if (rc->referenceSpaceType == app_space_type_) {
                space_change_pending_ = true;
                space_change_time_ = rc->changeTime;
                WARLOK_LOG_INFO("WARLOK_XR_RECENTER system recenter pending (pose valid %d)", rc->poseValid ? 1 : 0);
            }
        }
        ev.type = XR_TYPE_EVENT_DATA_BUFFER;
    }
    return true;
}

void OpenXrSession::update_hands(XrTime predicted_time, float dt, HandState out_hands[2]) {
    if (session_state_ == XR_SESSION_STATE_FOCUSED) {
        XrActiveActionSet aas{ action_set_, XR_NULL_PATH };
        XrActionsSyncInfo asi{ XR_TYPE_ACTIONS_SYNC_INFO };
        asi.countActiveActionSets = 1;
        asi.activeActionSets = &aas;
        xrSyncActions(xr_session_, &asi);
    }

    for (int h = 0; h < 2; ++h) {
        std::array<glm::vec3, kHandJointCount> raw_j{};
        std::array<float, kHandJointCount> raw_r{};
        bool joints_ok = false;

        // Lazily create XR_EXT_hand_tracking handles ONLY after Android permission is granted!
        // (Fixes Playtest Oct 21 crash on ungranted hand-joint query on PICO / Galaxy XR.)
        if (hand_tracking_allowed_ && has_hand_tracking_ && pfnCreateHandTrackerEXT_ &&
            hand_trackers_[h] == XR_NULL_HANDLE && xr_session_ != XR_NULL_HANDLE) {
            XrHandTrackerCreateInfoEXT htci{ XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT };
            htci.hand = (h == kHandLeft) ? XR_HAND_LEFT_EXT : XR_HAND_RIGHT_EXT;
            htci.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
            if (XR_SUCCEEDED(pfnCreateHandTrackerEXT_(xr_session_, &htci, &hand_trackers_[h]))) {
                WARLOK_LOG_INFO("WARLOK_XR_HANDS hand tracker %d created after permission grant", h);
            }
        }

        if (hand_tracking_allowed_ && hand_trackers_[h] != XR_NULL_HANDLE && pfnLocateHandJointsEXT_) {
            XrHandJointsLocateInfoEXT li{ XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT };
            li.baseSpace = app_space_;
            li.time = predicted_time;
            XrHandJointLocationEXT locs[XR_HAND_JOINT_COUNT_EXT]{};
            XrHandJointLocationsEXT lout{ XR_TYPE_HAND_JOINT_LOCATIONS_EXT };
            lout.jointCount = XR_HAND_JOINT_COUNT_EXT;
            lout.jointLocations = locs;
            const XrResult lr = pfnLocateHandJointsEXT_(hand_trackers_[h], &li, &lout);
            hand_raw_[h].locate = lr;
            hand_raw_[h].active = XR_SUCCEEDED(lr) && lout.isActive;
            hand_raw_[h].valid = 0;
            for (int j = 0; j < XR_HAND_JOINT_COUNT_EXT; ++j) {
                if (locs[j].locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) ++hand_raw_[h].valid;
            }
            // A hand's joints only when every joint's position is valid (WarlokXRHands.cpp:173-176): the PICO's runtime can
            // say a hand is active with none of its joints valid, and the old code built hands from those positions.
            // And only for a bare hand: with a controller in it the runtime's joints are a guess round the controller
            // (Heavenly Hollow main_android.cpp: bare = joints && the hand's profile isn't a controller's).
            if (XR_SUCCEEDED(lr) && lout.isActive && hand_raw_[h].valid == XR_HAND_JOINT_COUNT_EXT && !controller_in_hand_[h]) {
                joints_ok = true;
                for (int j = 0; j < kHandJointCount; ++j) {
                    raw_j[j] = to_world(to_glm(locs[j].pose.position));
                    raw_r[j] = locs[j].radius;
                }
            }
        }

        auto get_float = [&](XrAction act) {
            XrActionStateGetInfo gi{ XR_TYPE_ACTION_STATE_GET_INFO };
            gi.action = act;
            gi.subactionPath = hand_paths_[h];
            XrActionStateFloat st{ XR_TYPE_ACTION_STATE_FLOAT };
            if (XR_SUCCEEDED(xrGetActionStateFloat(xr_session_, &gi, &st)) && st.isActive) return st.currentState;
            return 0.0f;
        };
        auto get_bool_edge = [&](XrAction act) {
            XrActionStateGetInfo gi{ XR_TYPE_ACTION_STATE_GET_INFO };
            gi.action = act;
            gi.subactionPath = hand_paths_[h];
            XrActionStateBoolean st{ XR_TYPE_ACTION_STATE_BOOLEAN };
            if (XR_SUCCEEDED(xrGetActionStateBoolean(xr_session_, &gi, &st)) && st.isActive) {
                return st.currentState && st.changedSinceLastSync;
            }
            return false;
        };

        // The aim and grip poses: live only while their action is active and the pose is valid and tracked (a pose that is
        // only valid may be a stale one, and a hand hung on it would stay in the air).
        auto pose_live = [&](XrAction act, XrSpace space, XrSpaceLocation& loc) {
            XrActionStateGetInfo gi{ XR_TYPE_ACTION_STATE_GET_INFO };
            gi.action = act;
            gi.subactionPath = hand_paths_[h];
            XrActionStatePose ps{ XR_TYPE_ACTION_STATE_POSE };
            if (XR_FAILED(xrGetActionStatePose(xr_session_, &gi, &ps)) || !ps.isActive) return false;
            if (XR_FAILED(xrLocateSpace(space, app_space_, predicted_time, &loc))) return false;
            const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
                                              XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
            return (loc.locationFlags & need) == need;
        };
        XrSpaceLocation aim_loc{ XR_TYPE_SPACE_LOCATION };
        const bool aim_ok = pose_live(act_aim_pose_, aim_spaces_[h], aim_loc);
        XrSpaceLocation grip_loc{ XR_TYPE_SPACE_LOCATION };
        const bool grip_ok = pose_live(act_grip_pose_, grip_spaces_[h], grip_loc);

        glm::vec3 aim_pos = aim_ok ? to_world(to_glm(aim_loc.pose.position)) : glm::vec3(0.0f);
        glm::vec3 aim_dir = aim_ok ? seat_.dir(to_glm(aim_loc.pose.orientation) * glm::vec3(0, 0, -1)) : glm::vec3(0, 0, -1);
        glm::vec3 palm_pos = grip_ok ? to_world(to_glm(grip_loc.pose.position)) : glm::vec3(0.0f);
        // The grip pose in the game's palm convention (-Y out of the palm, -Z along the fingers). OpenXR's grip, as Heavenly
        // Hollow's gripFromHand has it: +X the palm's normal (into the right palm, out of the left), -Z from the little
        // finger to the thumb, +Y back toward the wrist.
        const glm::mat3 grip_to_palm = h == kHandRight
            ? glm::mat3(glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f))
            : glm::mat3(glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        glm::quat palm_rot = grip_ok ? glm::normalize(seat_.rot(to_glm(grip_loc.pose.orientation)) * glm::quat_cast(grip_to_palm))
                                     : glm::quat(1, 0, 0, 0);

        const float pinch_v = get_float(act_pinch_);
        const float grasp_v = get_float(act_grasp_);
        hand_raw_[h].aim = aim_ok;
        hand_raw_[h].grip = grip_ok;
        hand_raw_[h].pinch = pinch_v;
        hand_raw_[h].grasp = grasp_v;

        // A bare hand is its joints and nothing else, as Heavenly Hollow has it (main_android.cpp readInput: bare = every
        // joint valid and no controller; game.cpp conditionInput: through a loss "the runtime's own grip pose and grab (a
        // hand-interaction profile's, or a stale pose) are not this hand's"). Lost, it is ridden out for 0.4 s by the joint
        // filter and is then gone until its joints are back. The runtime's grip, aim, pinch and grasp speak only for a
        // controller, or on a runtime that gives no hand joints at all.
        // Until 2026-12-05 the engine did as Unreal's ghost hands do (WarlokXRPawn.cpp:483-508): a bare hand whose joints
        // were lost went on for up to 30 s as its last shape carried by PICO's grip pose, pressing by PICO's own pinch value,
        // which spikes on an open hand. That is a hand frozen in shape, somewhere the grip says, that can pinch by itself.
        const bool pose_hand = controller_in_hand_[h] || hand_trackers_[h] == XR_NULL_HANDLE;
        hand_filters_[h].update(out_hands[h], joints_ok || (pose_hand && (aim_ok || grip_ok)), joints_ok,
                                raw_j, raw_r, grip_ok && pose_hand, palm_pos, palm_rot,
                                pose_hand ? pinch_v : 0.0f, pose_hand ? grasp_v : 0.0f, aim_ok, aim_pos, aim_dir, dt,
                                h == kHandRight, false, controller_in_hand_[h]);
        out_hands[h].is_hand_tracking = !controller_in_hand_[h];
        HandState& oh = out_hands[h];
        // Never tracked lately (a controller, or a runtime that gives no joints): a hand posed from the grip, so there is
        // always a hand to see (Unreal's PosedJoints, WarlokXRPawn.cpp:509-513). Not when the grip sits at the head: no hand
        // is there (the PICO emulator reports its controller at the eye, and a hand drawn there fills the view).
        if (!oh.joints_valid && pose_hand && grip_ok && glm::length(palm_pos - head_world_) > 0.15f) {
            const glm::vec3 wrist = palm_pos + palm_rot * glm::vec3(0.0f, 0.005f, 0.048f);   // the grip sits at the palm
            synthesize_hand_joints(h, wrist, palm_rot, pinch_v, grasp_v, oh.joints, oh.radii);
            oh.joints_posed = true;
            oh.wrist_pos = wrist;
            oh.hand_dir = palm_rot * glm::vec3(0.0f, 0.0f, -1.0f);
        }
        // What the hand is, each time it changes; and each loss, as Heavenly Hollow logs them ("back after N ms, held through
        // it" / "lost for over 400 ms: letting go"), so a session's log says how often the tracker dropped a hand and for how long.
        const bool coasting = hand_filters_[h].joints_.state() == JointFilter::State::Coasting;
        const int src = oh.joints_posed ? 3 : oh.joints_valid ? (coasting ? 2 : 1) : 0;
        if (src != hand_src_[h]) {
            const int was = hand_src_[h];
            hand_src_[h] = src;
            const double now_s = static_cast<double>(predicted_time) * 1e-9;
            if (src == 2) {
                hand_lost_at_[h] = now_s;
                ++reach_losses_[h][reach_bin(oh.palm_pos)];   // where it was lost: the held palm is its last seen place
            }
            if (was == 2 && src == 1) {
                ++hand_rode_out_[h];
                WARLOK_LOG_INFO("WARLOK_XR_HANDS %s hand back after %.0f ms, held through it (%d so far)", h == 0 ? "L" : "R",
                                (now_s - hand_lost_at_[h]) * 1000.0, hand_rode_out_[h]);
            } else if (was == 2 && src == 0) {
                ++hand_let_go_[h];
                WARLOK_LOG_INFO("WARLOK_XR_HANDS %s hand lost for over 400 ms: gone until its joints are back (%d so far)", h == 0 ? "L" : "R",
                                hand_let_go_[h]);
            } else if (src != 2) {
                WARLOK_LOG_INFO("WARLOK_XR_HANDS %s hand: %s", h == 0 ? "L" : "R",
                                src == 1 ? "tracked joints" : src == 3 ? "posed from the grip (a controller)" : "none");
            }
        }
        if (src == 1) reach_tracked_s_[h][reach_bin(oh.palm_pos)] += dt;
        out_hands[h].menu_pressed = get_bool_edge(act_menu_);
        out_hands[h].secondary_pressed = get_bool_edge(act_secondary_);
        out_hands[h].primary_pressed = get_bool_edge(act_primary_);
    }
}

bool OpenXrSession::begin_frame(XrFrameInput& out) {
    out = {};
    out.runtime_name = runtime_name_;
    out.refresh_rate_hz = refresh_hz_;
    out.passthrough_available = has_passthrough_;
    out.passthrough_active = passthrough_on_;

    poll_events(out.quit_requested);
    if (quit_requested_) out.quit_requested = true;
    out.session_running = session_running_;
    if (!session_running_ || out.quit_requested) {
        out.should_render = false;
        return true;
    }

    XrFrameWaitInfo fwi{ XR_TYPE_FRAME_WAIT_INFO };
    frame_state_ = { XR_TYPE_FRAME_STATE };
    if (XR_FAILED(xrWaitFrame(xr_session_, &fwi, &frame_state_))) {
        out.should_render = false;
        return true;
    }

    XrFrameBeginInfo fbi{ XR_TYPE_FRAME_BEGIN_INFO };
    if (XR_FAILED(xrBeginFrame(xr_session_, &fbi))) {
        out.should_render = false;
        return true;
    }
    frame_begun_ = true;
    log_runtime_metrics(static_cast<double>(frame_state_.predictedDisplayTime) * 1e-9);

    const XrTime t = frame_state_.predictedDisplayTime;
    float dt = (prev_predicted_time_ > 0 && t > prev_predicted_time_)
                   ? static_cast<float>((t - prev_predicted_time_) * 1e-9)
                   : (1.0f / refresh_hz_);
    dt = std::clamp(dt, 0.002f, 0.05f);
    prev_predicted_time_ = t;
    out.time_sec = static_cast<double>(t) * 1e-9;
    out.dt = dt;

    if (!frame_state_.shouldRender) {
        out.should_render = false;
        return true;
    }

    XrViewLocateInfo vli{ XR_TYPE_VIEW_LOCATE_INFO };
    vli.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    vli.displayTime = t;
    vli.space = app_space_;
    XrViewState vstate{ XR_TYPE_VIEW_STATE };
    uint32_t vcount = 2;
    if (XR_FAILED(xrLocateViews(xr_session_, &vli, &vstate, 2, &vcount, views_)) || vcount < 2) {
        out.should_render = false;
        return true;
    }

    // The seat (Unreal's seated recenter, WarlokXRPlayerController.cpp:1652-1660): once a session, 0.6 s after the head
    // has a pose, put the eye in front of the board facing it, wherever the runtime's floor origin is in the room.
    const bool head_ok = (vstate.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT) &&
                         (vstate.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT);
    if (head_ok) {
        const glm::vec3 raw_head = 0.5f * (to_glm(views_[0].pose.position) + to_glm(views_[1].pose.position));
        const glm::quat raw_rot = to_glm(views_[0].pose.orientation);
        out.raw_head_pos = raw_head;
        out.raw_head_rot = raw_rot;
        last_raw_head_ = raw_head;
        if (!seated_) {
            seat_wait_ += dt;
            if (seat_wait_ > 0.6f) {
                take_seat(raw_head, raw_rot, SeatYaw::FaceBoard, "session start");
                out.seated_now = true;
            }
        } else if (space_change_pending_ && t >= space_change_time_ && head_settle_.waiting) {
            // The runtime's recenter landing while the head is still settling after the headset came back: the jump PICO's
            // note describes, announced. The seat it asks for is taken from the settled head, not from this frame's.
            space_change_pending_ = false;
            reseat_at_settle_ = true;
            head_settle_.restart();
            WARLOK_LOG_INFO("WARLOK_XR_RECENTER system recenter inside the settle window: the wait starts again");
        } else if (space_change_pending_ && t >= space_change_time_) {
            take_seat(raw_head, raw_rot, SeatYaw::Reset, "system recenter");
        } else if (head_settle_.waiting && user_present_ && head_settle_.step(dt, true, raw_head.y)) {
            // The headset is back on and the head has settled (WarlokXRPlayerController.cpp:1658-1663, RecenterKeepSeat
            // after RecenterWait): the table stays where it stood this session, and the game puts its tablet back where
            // the eye is now. Unreal waits a flat 0.6 s; PICO's warm resume needs the settled tail (HeadSettle).
            if (reseat_at_settle_) take_seat(raw_head, raw_rot, SeatYaw::Reset, "system recenter, from the settled head");
            reseat_at_settle_ = false;
            out.seated_now = true;
            WARLOK_LOG_INFO("WARLOK_XR_RECENTER headset back: the kept seat, head %.0f cm over the floor, settled after %.2f s",
                            head_settle_.settled_y * 100.0f, head_settle_.t);
        }
    } else if (head_settle_.waiting && user_present_) {
        head_settle_.step(dt, false, 0.0f);   // no pose: the window's clock still runs, and it waits for one
    }
    out.head_settling = head_settle_.waiting;
    if (space_change_pending_ && seated_ && t >= space_change_time_ && !head_ok) {
        space_change_pending_ = false; // no pose to seat with: keep the seat we have
    }

    out.camera.eye_count = 2;
    out.camera.time_sec = static_cast<float>(out.time_sec);
    out.camera.clear_color = passthrough_on_ ? glm::vec4(0.0f, 0.0f, 0.0f, 0.0f)
                                             : glm::vec4(0.025f, 0.022f, 0.032f, 1.0f);
    for (int e = 0; e < 2; ++e) {
        const glm::vec3 eye_pos = to_world(to_glm(views_[e].pose.position));
        const glm::quat eye_rot = seat_.rot(to_glm(views_[e].pose.orientation));
        const glm::mat4 eye_world = glm::translate(glm::mat4(1.0f), eye_pos) * glm::mat4_cast(eye_rot);
        out.camera.view[e] = glm::inverse(eye_world);
        out.camera.proj[e] = xr_create_projection_vulkan(views_[e].fov, 0.03f, 40.0f);
        out.camera.eye_pos[e] = eye_pos;

        proj_views_[e] = { XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW };
        proj_views_[e].pose = views_[e].pose;
        proj_views_[e].fov = views_[e].fov;
        proj_views_[e].subImage.swapchain = swapchain_;
        proj_views_[e].subImage.imageRect = { {0, 0}, { static_cast<int32_t>(eye_w_), static_cast<int32_t>(eye_h_) } };
        proj_views_[e].subImage.imageArrayIndex = static_cast<uint32_t>(e);
    }

    out.seat = seat_;
    out.seat.shift.y += eye_height_bias_m_;
    out.seat_valid = seated_ && head_ok;
    out.head.pos = 0.5f * (out.camera.eye_pos[0] + out.camera.eye_pos[1]);
    out.head.rot = seat_.rot(to_glm(views_[0].pose.orientation));
    out.head.forward = out.head.rot * glm::vec3(0, 0, -1);
    out.head.right   = out.head.rot * glm::vec3(1, 0, 0);
    out.head.up      = out.head.rot * glm::vec3(0, 1, 0);

    head_world_ = out.head.pos;
    out.focused = session_state_ == XR_SESSION_STATE_FOCUSED;
    out.user_present = user_present_;
    // Without input focus the hands belong to the system menu (PICO: pause and take no input until focus is back). They are
    // not read at all, so a pinch on the system's own panel can't press anything of ours; what they held is let go.
    if (out.focused) {
        update_hands(t, dt, out.hands);
    } else {
        for (auto& f : hand_filters_) f.reset();
    }

    // Once a minute, for each hand the tracker saw: how long it was tracked and how often it was lost, by the palm's distance
    // from the eye, and its one-sample jumps of 3 to 15 cm. PICO documents hand tracking to 50 cm and the far ranks are 60 to
    // 80 cm away; these lines say what this headset really does there (docs/XR_RELEASE_GOAL.md, decisions 9 and 11).
    reach_line_t_ += dt;
    if (reach_line_t_ >= 60.0f) {
        reach_line_t_ = 0.0f;
        for (int h = 0; h < 2; ++h) {
            const float* ts = reach_tracked_s_[h];
            const int* ls = reach_losses_[h];
            float total = 0.0f;
            int lost = 0;
            for (int b = 0; b < kReachBins; ++b) { total += ts[b]; lost += ls[b]; }
            if (total > 0.5f || lost > 0) {
                WARLOK_LOG_INFO("WARLOK_XR_HANDREACH %s, the last minute, seconds tracked / losses by the palm's distance from the eye: under 40 cm %.0f/%d, 40-50 %.0f/%d, 50-60 %.0f/%d, 60-70 %.0f/%d, 70+ %.0f/%d | one-sample jumps of 3-15 cm: %d",
                                h == 0 ? "L" : "R", ts[0], ls[0], ts[1], ls[1], ts[2], ls[2], ts[3], ls[3], ts[4], ls[4],
                                hand_filters_[h].joints_.spikes);
            }
            for (int b = 0; b < kReachBins; ++b) { reach_tracked_s_[h][b] = 0.0f; reach_losses_[h][b] = 0; }
            hand_filters_[h].joints_.spikes = 0;
        }
    }

    // The hand trace: once a second while it runs. Positions relative to the head, in the head's frame (cm: right, up, ahead).
    if (hand_trace_left_ > 0.0f) {
        hand_trace_left_ -= dt;
        hand_trace_t_ += dt;
        if (hand_trace_t_ >= 1.0f) {
            hand_trace_t_ = 0.0f;
            const glm::quat inv = glm::inverse(out.head.rot);
            for (int h = 0; h < 2; ++h) {
                const auto& hs = out.hands[h];
                const glm::vec3 w = inv * (hs.wrist_pos - out.head.pos) * 100.0f;
                const glm::vec3 it = inv * (hs.index_tip - out.head.pos) * 100.0f;
                const glm::vec3 pn = inv * (hs.palm_rot * glm::vec3(0.0f, -1.0f, 0.0f));
                WARLOK_LOG_INFO("WARLOK_XR_HANDTRACE %s: runtime active %d, joints valid %d/26, controller %d, aim %d grip %d, its pinch %.2f grasp %.2f | game: %s, pinch %.2f %s, fist %.2f %s | wrist (%.0f, %.0f, %.0f) tip (%.0f, %.0f, %.0f) cm right/up/ahead of the eye, palm faces (%.1f, %.1f, %.1f), tip radius %.1f mm | bad frames %d",
                                h == 0 ? "L" : "R", hand_raw_[h].active ? 1 : 0, hand_raw_[h].valid, controller_in_hand_[h] ? 1 : 0,
                                hand_raw_[h].aim ? 1 : 0, hand_raw_[h].grip ? 1 : 0, hand_raw_[h].pinch, hand_raw_[h].grasp,
                                !hs.tracked ? "no hand" : hs.joints_held ? "shape held" : hs.joints_valid ? "joints" : hs.joints_posed ? "posed" : "ray only",
                                hs.pinch_strength, hs.pinch_down ? "DOWN" : "up", hs.grasp_strength, hs.grasp_down ? "DOWN" : "up",
                                w.x, w.y, -w.z, it.x, it.y, -it.z, pn.x, pn.y, -pn.z, hs.radii[kJointIndexTip] * 1000.0f,
                                hand_filters_[h].joints_.glitches);
                hand_filters_[h].joints_.glitches = 0;
            }
        }
    }

    // Acquire + Wait swapchain image with Playtest 25 critical 1.0 s non-fatal timeout!
    XrSwapchainImageAcquireInfo ai{ XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
    if (XR_FAILED(xrAcquireSwapchainImage(swapchain_, &ai, &acquired_idx_))) {
        image_acquired_ = false;
        out.should_render = false;
        return true;
    }
    XrSwapchainImageWaitInfo wi{ XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
    wi.timeout = 1000000000LL; // 1.0 s timeout — non-fatal skip on expiry!
    XrResult wr = xrWaitSwapchainImage(swapchain_, &wi);
    if (wr != XR_SUCCESS) {
        WARLOK_LOG_WARN("xrWaitSwapchainImage non-fatal status=%d (skipping frame)", static_cast<int>(wr));
        XrSwapchainImageReleaseInfo ri{ XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
        xrReleaseSwapchainImage(swapchain_, &ri);
        image_acquired_ = false;
        out.should_render = false;
        return true;
    }
    image_acquired_ = true;
    out.should_render = true;
    return true;
}

bool OpenXrSession::submit_and_end_frame(render::Renderer& renderer, const std::string& /*screenshot_path*/) {
    if (!frame_begun_) return true;

    std::vector<const XrCompositionLayerBaseHeader*> layers;
    XrCompositionLayerProjection proj_layer{ XR_TYPE_COMPOSITION_LAYER_PROJECTION };

    if (image_acquired_) {
        renderer.render_to_external_target(sc_images_[acquired_idx_], sc_views_[acquired_idx_], eye_w_, eye_h_,
                                           swapchain_fdm_ && acquired_idx_ < fdm_views_.size() ? fdm_views_[acquired_idx_] : VK_NULL_HANDLE);
        XrSwapchainImageReleaseInfo ri{ XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
        xrReleaseSwapchainImage(swapchain_, &ri);
        image_acquired_ = false;

        proj_layer.layerFlags = passthrough_on_ ? XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT : 0;
        proj_layer.space = app_space_;
        proj_layer.viewCount = 2;
        proj_layer.views = proj_views_;
        layers.push_back(reinterpret_cast<const XrCompositionLayerBaseHeader*>(&proj_layer));
    }

    XrFrameEndInfo fei{ XR_TYPE_FRAME_END_INFO };
    fei.displayTime = frame_state_.predictedDisplayTime;
    fei.environmentBlendMode = (passthrough_on_ && has_passthrough_)
                                   ? XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND
                                   : XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    fei.layerCount = static_cast<uint32_t>(layers.size());
    fei.layers = layers.empty() ? nullptr : layers.data();
    xrEndFrame(xr_session_, &fei);
    frame_begun_ = false;
    return true;
}

void OpenXrSession::trigger_haptic(int hand, float amplitude, float duration_ms) {
    if (hand < 0 || hand > 1 || !xr_session_ || !act_haptic_) return;
    XrHapticVibration vib{ XR_TYPE_HAPTIC_VIBRATION };
    vib.amplitude = std::clamp(amplitude, 0.0f, 1.0f);
    vib.duration = static_cast<XrDuration>(std::max(duration_ms, 10.0f) * 1e6f);
    vib.frequency = XR_FREQUENCY_UNSPECIFIED;
    XrHapticActionInfo hai{ XR_TYPE_HAPTIC_ACTION_INFO };
    hai.action = act_haptic_;
    hai.subactionPath = hand_paths_[hand];
    xrApplyHapticFeedback(xr_session_, &hai, reinterpret_cast<const XrHapticBaseHeader*>(&vib));
}

int OpenXrSession::reach_bin(const glm::vec3& palm) const {
    const float cm = glm::length(palm - head_world_) * 100.0f;
    return std::clamp(static_cast<int>((cm - 30.0f) / 10.0f), 0, kReachBins - 1);   // under 40, 40-50, 50-60, 60-70, 70+
}

void OpenXrSession::trace_hands(float seconds) { hand_trace_left_ = seconds; hand_trace_t_ = 1.0f; }

// Foveation's level (0 none .. 3 high), dynamic: the runtime lowers it when the GPU has room (Unreal's
// xr.OpenXRFBFoveationDynamic 1). The perf probe steps through the levels.
void OpenXrSession::set_foveation_level(int level) {
    if (!swapchain_fdm_ || !pfnCreateFoveationProfileFB_ || !pfnUpdateSwapchainFB_ || !pfnDestroyFoveationProfileFB_) return;
    XrFoveationLevelProfileCreateInfoFB lvl{ XR_TYPE_FOVEATION_LEVEL_PROFILE_CREATE_INFO_FB };
    lvl.level = static_cast<XrFoveationLevelFB>(std::clamp(level, 0, 3));
    lvl.verticalOffset = 0.0f;
    lvl.dynamic = level > 0 ? XR_FOVEATION_DYNAMIC_LEVEL_ENABLED_FB : XR_FOVEATION_DYNAMIC_DISABLED_FB;
    XrFoveationProfileCreateInfoFB pci{ XR_TYPE_FOVEATION_PROFILE_CREATE_INFO_FB };
    pci.next = &lvl;
    XrFoveationProfileFB prof = XR_NULL_HANDLE;
    if (XR_SUCCEEDED(pfnCreateFoveationProfileFB_(xr_session_, &pci, &prof))) {
        XrSwapchainStateFoveationFB state{ XR_TYPE_SWAPCHAIN_STATE_FOVEATION_FB };
        state.profile = prof;
        const XrResult r = pfnUpdateSwapchainFB_(swapchain_, reinterpret_cast<XrSwapchainStateBaseHeaderFB*>(&state));
        pfnDestroyFoveationProfileFB_(prof);
        foveation_level_ = XR_SUCCEEDED(r) ? level : foveation_level_;
        WARLOK_LOG_INFO("WARLOK_XR_FOVEATION level %d%s (%d)", level, level > 0 ? ", dynamic" : "", static_cast<int>(r));
    }
}

void OpenXrSession::set_passthrough(bool enabled) {
    passthrough_on_ = enabled && has_passthrough_;
}

// RECENTER VIEW (pause menu, the placer's CENTER, warlok.XR.Recenter): seat again, facing the board
// (WarlokXRPlayerController.cpp:1952-1955, Recenter(true)).
void OpenXrSession::recenter() {
    if (!xr_session_ || !view_space_ || !app_space_) return;
    XrSpaceLocation loc{ XR_TYPE_SPACE_LOCATION };
    if (XR_SUCCEEDED(xrLocateSpace(view_space_, app_space_, prev_predicted_time_, &loc)) &&
        (loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) &&
        (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
        take_seat(to_glm(loc.pose.position), to_glm(loc.pose.orientation), SeatYaw::FaceBoard, "recenter view");
    } else {
        WARLOK_LOG_WARN("WARLOK_XR_RECENTER skipped (no head pose)");
    }
}

void OpenXrSession::take_seat(const glm::vec3& head_pos, const glm::quat& head_rot, SeatYaw mode, const char* why) {
    seat_ = seat_head(seat_, head_pos, head_rot, mode, {}, desk_);
    seated_ = true;
    for (auto& f : hand_filters_) f.reanchor();   // the hands' world positions jump with the seat
    space_change_pending_ = false;
    const SeatPlace place = seat_describe(seat_, head_pos);
    WARLOK_LOG_INFO("WARLOK_XR_RECENTER %s: head %.0f cm over the floor at (%.2f, %.2f) m from the origin, turn %.0f deg, %s; the felt "
                    "%.0f cm over the floor (%s), the eye %.0f cm from the board's centre",
                    why, head_pos.y * 100.0f, head_pos.x, head_pos.z, glm::degrees(seat_.yaw),
                    seat_is_standing(head_pos) ? "standing" : "seated", place.felt * 100.0f,
                    seat_at_desk(desk_, head_pos) ? "the kept table's height" : "by the eye", place.eye_to_board * 100.0f);
}

bool OpenXrSession::refit_height() {
    if (!seated_ || !xr_session_ || !view_space_ || !app_space_ || session_state_ != XR_SESSION_STATE_FOCUSED) return false;
    XrSpaceLocation loc{ XR_TYPE_SPACE_LOCATION };
    if (XR_FAILED(xrLocateSpace(view_space_, app_space_, prev_predicted_time_, &loc)) ||
        !(loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) || !(loc.locationFlags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT)) {
        return false;
    }
    const glm::vec3 head = to_glm(loc.pose.position);
    seat_ = seat_height(seat_, head, {}, desk_);
    for (auto& f : hand_filters_) f.reanchor();
    WARLOK_LOG_INFO("WARLOK_XR_RECENTER height only: head %.0f cm over the floor, the table where it stood", head.y * 100.0f);
    return true;
}

void OpenXrSession::adjust_eye_height(float delta_m) {
    eye_height_bias_m_ = std::clamp(eye_height_bias_m_ + delta_m, -0.35f, 0.35f);
}

void OpenXrSession::set_hand_tracking_allowed(bool allowed) {
    hand_tracking_allowed_ = allowed;
    WARLOK_LOG_INFO("WARLOK_XR_PERMISSION hand_tracking_allowed=%d", allowed ? 1 : 0);
}

void OpenXrSession::set_refresh_rate(float hz) {
    if (has_refresh_rate_ && pfnRequestDisplayRefreshRateFB_ && xr_session_) {
        if (XR_SUCCEEDED(pfnRequestDisplayRefreshRateFB_(xr_session_, hz))) {
            refresh_hz_ = hz;
        }
    }
}

void OpenXrSession::shutdown() {
    if (vk_dev_) {
        vkDeviceWaitIdle(vk_dev_);
        for (VkImageView v : sc_views_) if (v) vkDestroyImageView(vk_dev_, v, nullptr);
        sc_views_.clear();
        for (VkImageView v : fdm_views_) if (v) vkDestroyImageView(vk_dev_, v, nullptr);
        fdm_views_.clear();
        sc_images_.clear();
    }
    for (int h = 0; h < 2; ++h) {
        if (hand_trackers_[h] && pfnDestroyHandTrackerEXT_) {
            pfnDestroyHandTrackerEXT_(hand_trackers_[h]);
            hand_trackers_[h] = XR_NULL_HANDLE;
        }
        if (aim_spaces_[h]) { xrDestroySpace(aim_spaces_[h]); aim_spaces_[h] = XR_NULL_HANDLE; }
        if (grip_spaces_[h]) { xrDestroySpace(grip_spaces_[h]); grip_spaces_[h] = XR_NULL_HANDLE; }
    }
    if (swapchain_) { xrDestroySwapchain(swapchain_); swapchain_ = XR_NULL_HANDLE; }
    if (app_space_) { xrDestroySpace(app_space_); app_space_ = XR_NULL_HANDLE; }
    if (view_space_) { xrDestroySpace(view_space_); view_space_ = XR_NULL_HANDLE; }
    if (action_set_) { xrDestroyActionSet(action_set_); action_set_ = XR_NULL_HANDLE; }
    if (xr_session_) { xrDestroySession(xr_session_); xr_session_ = XR_NULL_HANDLE; }
    if (xr_instance_) { xrDestroyInstance(xr_instance_); xr_instance_ = XR_NULL_HANDLE; }
    if (vk_ctx_) vk_ctx_->shutdown();
    if (vk_dev_) { vkDestroyDevice(vk_dev_, nullptr); vk_dev_ = VK_NULL_HANDLE; }
    if (vk_inst_) { vkDestroyInstance(vk_inst_, nullptr); vk_inst_ = VK_NULL_HANDLE; }
}

#else // Non-Android stub

void OpenXrSession::shutdown() {}
bool OpenXrSession::begin_frame(XrFrameInput&) { return false; }
bool OpenXrSession::submit_and_end_frame(render::Renderer&, const std::string&) { return false; }
void OpenXrSession::trigger_haptic(int, float, float) {}
void OpenXrSession::set_passthrough(bool) {}
void OpenXrSession::set_foveation_level(int) {}
void OpenXrSession::trace_hands(float) {}
void OpenXrSession::recenter() {}
void OpenXrSession::set_refresh_rate(float) {}
void OpenXrSession::adjust_eye_height(float) {}
void OpenXrSession::set_hand_tracking_allowed(bool) {}

#endif

} // namespace warlok::xr
