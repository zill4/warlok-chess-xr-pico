#include "render/renderer.h"
#include "render/library_textures.h"
#include "core/cvar.h"
#include "core/log.h"
#include "warlok_embedded_shaders.h"

#include "stb/stb_image_write.h"
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>

namespace warlok::render {

namespace {

// warlok.R.TileGpu and warlok.R.LogOrder (Renderer::TileGpuBit). File statics: the cvar registry keeps pointers to them.
int g_tile_gpu = 31;
int g_log_order = 0;
bool tile_gpu(int bit) { return (g_tile_gpu & bit) != 0; }

struct alignas(16) SceneUboData {
    glm::mat4 viewProj[2];
    glm::vec4 eyePos[2];
    glm::mat4 shadowViewProj;
    glm::vec4 sunDirIntensity;
    glm::vec4 sunColor;
    glm::vec4 spotPosRadius;
    glm::vec4 spotDirCos;
    glm::vec4 spotColor;
    glm::vec4 skySH0;
    glm::vec4 skySH1;
    glm::vec4 skySH2;
    glm::vec4 params;
    // Library materials (lib_scene.frag), 2026-12-04
    glm::vec4 sh9[9];       // sky irradiance SH, rgb
    glm::vec4 envParams;    // x = env mips, y = sky intensity, z = has env, w = unused
    glm::vec4 lampPos;      // xyz, w = radius (m)
    glm::vec4 lampDir;      // xyz (from the lamp), w = cos outer
    glm::vec4 lampColor;    // rgb = linear colour x intensity at 1 m, w = cos inner
    glm::vec4 fake[4];      // family runtime inputs
    glm::mat4 ueFromWorld;  // engine world (m) -> Unreal world (uu)
    glm::vec4 probe;        // the perf probe's shader switches (warlok.PerfProbe): x = no noise, y = one shadow tap
};

// One library material's constants (std140), lib_scene.frag MatParams.
struct alignas(16) MatUboData {
    glm::vec4 tint;
    glm::vec4 color1;
    glm::vec4 s0;
    glm::vec4 s1;
    glm::vec4 s2;
    glm::ivec4 info;        // x family, y blend, z texture bits, w flags (1 two-sided, 2 unlit)
    glm::vec4 x[24];        // M_TileMarble's colours; the FX families' scalars (x[0..11]) and colours (x[12..23])
};
static_assert(sizeof(MatUboData) <= 512, "MatUboData must fit lib_ubo_stride_");

// The FX families' parameters in the order lib_scene.frag reads them (SP(i) = scalar i, VP(i) = colour i), with the
// master's defaults from Tools/setup_fx_content.py (and setup_tiles3d_content.py for M_Tile3D_Emissive).
struct FxParams {
    std::vector<std::pair<const char*, float>> sc;
    std::vector<std::pair<const char*, glm::vec3>> vc;
};
const FxParams* fx_params(MatFamily f) {
    static const FxParams water{
        { {"RippleTiling", 6.0f}, {"RipplePanAU", 0.030f}, {"RipplePanAV", 0.017f}, {"RipplePanBU", -0.021f},
          {"RipplePanBV", 0.026f}, {"RippleStrength", 0.55f}, {"DepthGain", 2.2f}, {"DepthPow", 1.0f}, {"TintAmount", 0.5f},
          {"FoamNoiseTiling", 8.0f}, {"FoamPanU", 0.013f}, {"FoamPanV", -0.021f}, {"FoamNoise", 0.35f}, {"FoamLo", 0.42f},
          {"FoamHi", 0.72f}, {"FoamAmount", 1.0f}, {"FresnelExp", 4.0f}, {"FresnelAmount", 0.55f}, {"SelfLit", 0.18f},
          {"FresnelGlow", 0.35f}, {"FoamGlow", 0.25f}, {"WaterRough", 0.05f}, {"FoamRough", 0.45f}, {"Specular", 0.65f} },
        { {"Tint", {1, 1, 1}}, {"DeepColor", {0.004f, 0.018f, 0.055f}}, {"ShallowColor", {0.02f, 0.26f, 0.34f}},
          {"FoamColor", {0.86f, 0.95f, 1.0f}}, {"FresnelColor", {0.55f, 0.92f, 1.0f}} } };
    static const FxParams lava{
        { {"RoughScale", 1.0f}, {"RoughAdd", 0.0f}, {"MetalScale", 1.0f}, {"NoiseTiling", 3.0f}, {"FlowPan1U", 0.010f},
          {"FlowPan1V", 0.022f}, {"FlowPan2U", -0.017f}, {"FlowPan2V", 0.011f}, {"Distort", 0.003f}, {"FlowAmount", 0.6f},
          {"CrustLo", 0.3f}, {"CrustHi", 0.75f}, {"CoreLo", 1.0f}, {"CoreHi", 1.45f}, {"PulseSpeed", 0.3f},
          {"PulseAmount", 0.25f}, {"PulseSpread", 1.5f}, {"EmissiveStrength", 3.2f}, {"CrustDarken", 0.8f}, {"CrustRough", 0.75f} },
        { {"Tint", {1, 1, 1}}, {"CoreColor", {1.0f, 0.62f, 0.16f}}, {"CrustColor", {0.018f, 0.012f, 0.012f}} } };
    static const FxParams disk{
        { {"BaseDim", 0.25f}, {"DiskRough", 0.3f}, {"CentreU", 0.5f}, {"CentreV", 0.5f}, {"AxisAngle", 0.0f},
          {"AxisRatio", 1.0f}, {"InnerRadius", 0.09f}, {"OuterRadius", 0.2f}, {"Arms", 2.0f}, {"Twist", 2.2f},
          {"SwirlSpeed", 0.10f}, {"Arms2", 3.0f}, {"Twist2", 4.0f}, {"SwirlSpeed2", 0.17f}, {"Band2Mix", 0.35f},
          {"BandSharp", 2.0f}, {"TexSpin", -0.3f}, {"MidPos", 0.35f}, {"OuterBright", 0.3f}, {"Falloff", 1.5f},
          {"EdgeWidth", 0.12f}, {"EdgeBoost", 1.5f}, {"MaskAmount", 0.0f}, {"TexAmount", 1.0f}, {"BandAmount", 0.8f},
          {"FlickerSpeed", 2.3f}, {"FlickerAmount", 0.1f}, {"EmissiveStrength", 4.0f} },
        { {"Tint", {1, 1, 1}}, {"InnerColor", {1.0f, 0.82f, 0.42f}}, {"MidColor", {1.0f, 0.32f, 0.05f}},
          {"OuterColor", {0.6f, 0.02f, 0.03f}} } };
    static const FxParams vd{
        { {"CentreU", 0.5f}, {"CentreV", 0.5f}, {"AxisAngle", 0.0f}, {"AxisRatio", 1.0f}, {"InnerRadius", 0.09f},
          {"RimWidth", 0.22f}, {"RimExp", 3.0f}, {"FresnelRim", 0.6f}, {"RimPulseSpeed", 0.5f}, {"RimPulse", 0.25f},
          {"RimStrength", 3.0f}, {"GlintCount", 5.0f}, {"GlintSpeed", 0.05f}, {"GlintSharp", 30.0f}, {"GlintAmount", 2.5f} },
        { {"RimColor", {0.5f, 0.22f, 1.0f}}, {"GlintColor", {0.92f, 0.86f, 1.0f}}, {"VoidColor", {0, 0, 0}} } };
    static const FxParams glow{
        { {"RoughScale", 1.0f}, {"RoughAdd", 0.0f}, {"MetalScale", 1.0f}, {"ColorMix", 0.0f}, {"CrawlTiling", 4.0f},
          {"CrawlPanU", 0.04f}, {"CrawlPanV", -0.03f}, {"CrawlAmount", 0.3f}, {"PulseSpeed", 0.5f}, {"PulseAmount", 0.2f},
          {"FlickerRate", 6.0f}, {"FlickerThreshold", 0.85f}, {"FlickerAmount", 0.0f}, {"FlashBoost", 0.0f},
          {"EmissiveStrength", 2.5f} },
        { {"Tint", {1, 1, 1}}, {"GlowColor", {1, 1, 1}} } };
    static const FxParams hl{
        { {"Round", 0.0f}, {"EdgeInset", 0.07f}, {"EdgeWidth", 0.012f}, {"HaloSpread", 5.0f}, {"HaloAmount", 0.45f},
          {"InnerFade", 0.2f}, {"InnerAmount", 0.22f}, {"CentreAmount", 0.0f}, {"CornerLen", 0.22f}, {"CornerBoost", 1.2f},
          {"SweepSpeed", 0.12f}, {"SweepSharp", 6.0f}, {"SweepAmount", 0.6f}, {"StarSize", 0.2f}, {"StarThin", 0.07f},
          {"TwinkleSpeed", 0.4f}, {"TwinklePow", 3.0f}, {"StarMin", 0.3f}, {"StarAmount", 1.5f}, {"PulseSpeed", 0.45f},
          {"PulseAmount", 0.18f}, {"Glow", 1.6f}, {"Opacity", 1.0f} },
        { {"Color", {1.0f, 0.62f, 0.18f}}, {"StarColor", {1.0f, 0.9f, 0.7f}} } };
    static const FxParams star{
        { {"RoughScale", 1.0f}, {"RoughAdd", 0.0f}, {"MetalScale", 1.0f}, {"GroundLumLo", 0.05f}, {"GroundLumHi", 0.22f},
          {"GroundSatLo", 0.05f}, {"GroundSatHi", 0.18f}, {"UpLo", 0.55f}, {"UpHi", 0.85f}, {"SpaceTint", 0.7f},
          {"NebulaScale", 0.008f}, {"NebulaPanU", 0.004f}, {"NebulaPanV", -0.003f}, {"NebulaPow", 1.6f}, {"HoleX", 0.0f},
          {"HoleY", 0.0f}, {"NebulaR0", 12.0f}, {"NebulaR1", 60.0f}, {"NebulaOuter", 0.35f}, {"NebulaAmount", 0.9f},
          {"StarCell", 5.0f}, {"StarDensity", 0.3f}, {"StarLen", 0.42f}, {"StarThin", 0.09f}, {"TwinkleSpeed", 0.35f},
          {"TwinklePow", 2.5f}, {"StarMin", 0.15f}, {"BigStarCell", 17.0f}, {"BigStarDensity", 0.22f}, {"BigStarLen", 0.48f},
          {"BigStarAmount", 1.6f}, {"StarBright", 4.0f}, {"DiskR0", 22.0f}, {"DiskR1", 38.0f}, {"DiskTwist", 1.6f},
          {"SwirlSpeed", 0.07f}, {"SwirlSpeed2", 0.11f}, {"DiskAmount", 0.0f}, {"PulseSpeed", 0.4f}, {"PulseAmount", 0.12f},
          {"EmissiveStrength", 3.0f} },
        { {"Tint", {1, 1, 1}}, {"SpaceColor", {0.008f, 0.006f, 0.03f}}, {"NebulaColorA", {0.10f, 0.03f, 0.32f}},
          {"NebulaColorB", {0.02f, 0.07f, 0.36f}}, {"StarColorA", {1.0f, 0.88f, 0.7f}}, {"DiskInner", {1.0f, 0.55f, 0.12f}},
          {"DiskOuter", {0.75f, 0.03f, 0.04f}} } };
    static const FxParams emis{
        { {"RoughScale", 1.0f}, {"RoughAdd", 0.0f}, {"MetalScale", 1.0f}, {"EmissiveStrength", 1.0f}, {"PanU", 0.0f},
          {"PanV", 0.0f}, {"PulseSpeed", 0.0f}, {"PulseAmount", 0.0f}, {"NoisePanX", 0.0f}, {"NoisePanY", 0.0f},
          {"NoiseScale", 0.02f}, {"NoiseAmount", 0.0f} },
        { {"Tint", {1, 1, 1}}, {"EmissiveColor", {1.0f, 0.32f, 0.06f}} } };
    switch (f) {
        case MatFamily::FxWater: return &water;
        case MatFamily::FxLava: return &lava;
        case MatFamily::FxDisk: return &disk;
        case MatFamily::FxVoid: return &vd;
        case MatFamily::FxGlowPulse: return &glow;
        case MatFamily::FxHighlight: return &hl;
        case MatFamily::FxStarGround: return &star;
        case MatFamily::Tile3DEmissive: return &emis;
        default: return nullptr;
    }
}

struct alignas(16) PushData {
    glm::mat4 model;
    glm::vec4 baseColor;
    glm::vec4 pbrParams;
    glm::vec4 rimEmissive;
    glm::vec4 extra;
};
static_assert(sizeof(PushData) == 128, "PushData must fit guaranteed 128-byte Vulkan push constant limit");

VkShaderModule create_shader_module(VkDevice dev, const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = bytes;
    ci.pCode = code;
    VkShaderModule mod = VK_NULL_HANDLE;
    vkCreateShaderModule(dev, &ci, nullptr, &mod);
    return mod;
}

uint64_t mat_key(TextureId a, TextureId b) {
    return (static_cast<uint64_t>(a) << 32) | static_cast<uint64_t>(b);
}

// The library shader's per-family modules (render/CMakeLists.txt, -DWARLOK_FAMILY=n), and the module a MatFamily draws
// with: Default, Translucent and Fx (0, 12, 13) run Tile3D's path, so they share its module.
struct SpvModule { const uint32_t* code; size_t bytes; };
const SpvModule kLibFamilySpv[] = {
    { spv::kLibSceneF1Frag, spv::kLibSceneF1FragBytes },   { spv::kLibSceneF2Frag, spv::kLibSceneF2FragBytes },
    { spv::kLibSceneF3Frag, spv::kLibSceneF3FragBytes },   { spv::kLibSceneF4Frag, spv::kLibSceneF4FragBytes },
    { spv::kLibSceneF5Frag, spv::kLibSceneF5FragBytes },   { spv::kLibSceneF6Frag, spv::kLibSceneF6FragBytes },
    { spv::kLibSceneF7Frag, spv::kLibSceneF7FragBytes },   { spv::kLibSceneF8Frag, spv::kLibSceneF8FragBytes },
    { spv::kLibSceneF9Frag, spv::kLibSceneF9FragBytes },   { spv::kLibSceneF10Frag, spv::kLibSceneF10FragBytes },
    { spv::kLibSceneF11Frag, spv::kLibSceneF11FragBytes }, { spv::kLibSceneF14Frag, spv::kLibSceneF14FragBytes },
    { spv::kLibSceneF15Frag, spv::kLibSceneF15FragBytes }, { spv::kLibSceneF16Frag, spv::kLibSceneF16FragBytes },
    { spv::kLibSceneF17Frag, spv::kLibSceneF17FragBytes }, { spv::kLibSceneF18Frag, spv::kLibSceneF18FragBytes },
    { spv::kLibSceneF19Frag, spv::kLibSceneF19FragBytes }, { spv::kLibSceneF20Frag, spv::kLibSceneF20FragBytes },
    { spv::kLibSceneF21Frag, spv::kLibSceneF21FragBytes }, { spv::kLibSceneF22Frag, spv::kLibSceneF22FragBytes },
    { spv::kLibSceneF23Frag, spv::kLibSceneF23FragBytes }, { spv::kLibSceneF24Frag, spv::kLibSceneF24FragBytes },
    { spv::kLibSceneF25Frag, spv::kLibSceneF25FragBytes },
};
constexpr int kLibFamilyModule[] = { 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 0, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22 };
static_assert(static_cast<int>(MatFamily::Tile3DEmissive) == 25 && std::size(kLibFamilyModule) == 26, "a family without a module");
int lib_module(MatFamily f) {
    const int i = static_cast<int>(f);
    return (i >= 0 && i < static_cast<int>(std::size(kLibFamilyModule))) ? kLibFamilyModule[i] : -1;
}

} // namespace

bool Renderer::init(VkContext* ctx, TextureManager* tex_mgr, MeshManager* mesh_mgr,
                    VkFormat color_format, uint32_t width, uint32_t height,
                    uint32_t eye_count, VkSampleCountFlagBits msaa_samples) {
    ctx_ = ctx;
    tex_mgr_ = tex_mgr;
    mesh_mgr_ = mesh_mgr;
    color_format_ = color_format;
    width_ = std::max(width, 64u);
    height_ = std::max(height, 64u);
    eye_count_ = (eye_count >= 2) ? 2u : 1u;
    msaa_ = (msaa_samples > ctx_->max_msaa()) ? ctx_->max_msaa() : msaa_samples;

    {
        // On the desktop the environment sets the two at launch, so the same build takes a still with and without.
        auto env_int = [](const char* name, int def) { const char* e = std::getenv(name); return (e && *e) ? std::atoi(e) : def; };
        g_tile_gpu = env_int("WARLOK_R_TILEGPU", g_tile_gpu);
        g_log_order = env_int("WARLOK_R_LOGORDER", g_log_order);
        auto& reg = core::CVarRegistry::instance();
        reg.register_int("warlok.R.TileGpu", g_tile_gpu,
                         "Renderer: what lets the tile GPU reject hidden pixels and shade less, a bitmask (31 = all). 1 opaques "
                         "near to far, the hall and duel room last; 2 back-face culling for one-sided materials; 4 opaque "
                         "materials through the shader with no discard (2 needs 4); 8 only the pieces cast shadows, no shadow "
                         "pass without one; 16 each library material family through its own shader module. "
                         "A bit out draws that part as before: for measuring on the headset.", &g_tile_gpu);
        reg.register_int("warlok.R.LogOrder", g_log_order,
                         "Renderer: log the opaque draw order of the Nth frame from now (1 = the next).", &g_log_order);
    }

    if (!create_descriptors()) return false;
    if (!create_shadow_resources()) return false;
    // The XR session asked this of the device before it made the eye images subsampled; asked again for the sample count
    // this renderer ended up with, so a mismatch is said rather than made.
    if (fdm_subsampled_ && !subsampled_targets_supported(ctx_->physical_device(), color_format_, width_, height_, eye_count_, msaa_)) {
        WARLOK_LOG_ERROR("WARLOK_XR_FOVEATION the eye images are subsampled, but this device can't make the pass's depth or %dx colour "
                         "subsampled: turn it off (FoveationSubsampled=0)", static_cast<int>(msaa_));
        return false;
    }
    if (!create_main_render_pass_and_targets()) return false;
    const auto pipe_t0 = std::chrono::steady_clock::now();
    if (!create_pipelines()) return false;
    WARLOK_LOG_INFO("WARLOK_R_PIPELINES 12 pipelines made in %.0f ms at init (the shadow, PBR, hand, quad and shared library ones)",
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - pipe_t0).count());

    for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
        auto& f = frames_[i];
        VkCommandBufferAllocateInfo cai{};
        cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cai.commandPool = ctx_->command_pool();
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(ctx_->device(), &cai, &f.cmd) != VK_SUCCESS) return false;

        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        vkCreateFence(ctx_->device(), &fci, nullptr, &f.fence);

        VkSemaphoreCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        vkCreateSemaphore(ctx_->device(), &sci, nullptr, &f.img_avail);
        vkCreateSemaphore(ctx_->device(), &sci, nullptr, &f.render_done);

        VkQueryPoolCreateInfo qpci{};
        qpci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qpci.queryCount = 2;
        vkCreateQueryPool(ctx_->device(), &qpci, nullptr, &f.query_pool);

        if (!ctx_->create_buffer(sizeof(SceneUboData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                 VMA_MEMORY_USAGE_AUTO_PREFER_HOST, true, f.scene_ubo)) return false;
        if (!ctx_->create_buffer(sizeof(glm::mat4) * kMaxSkinMatrices, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                 VMA_MEMORY_USAGE_AUTO_PREFER_HOST, true, f.skin_ssbo)) return false;

        VkDescriptorSetAllocateInfo dsai{};
        dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        dsai.descriptorPool = desc_pool_;
        dsai.descriptorSetCount = 1;
        dsai.pSetLayouts = &scene_set_layout_;
        if (vkAllocateDescriptorSets(ctx_->device(), &dsai, &f.scene_set) != VK_SUCCESS) return false;

        VkDescriptorBufferInfo ubo_info{ f.scene_ubo.buffer, 0, sizeof(SceneUboData) };
        VkDescriptorBufferInfo skin_info{ f.skin_ssbo.buffer, 0, sizeof(glm::mat4) * kMaxSkinMatrices };
        VkDescriptorImageInfo shadow_info{ shadow_sampler_, shadow_img_.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL };

        VkWriteDescriptorSet writes[3]{};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = f.scene_set;
        writes[0].dstBinding = 0;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[0].pBufferInfo = &ubo_info;

        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = f.scene_set;
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[1].pBufferInfo = &skin_info;

        writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[2].dstSet = f.scene_set;
        writes[2].dstBinding = 2;
        writes[2].descriptorCount = 1;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[2].pImageInfo = &shadow_info;

        vkUpdateDescriptorSets(ctx_->device(), 3, writes, 0, nullptr);
    }
    update_scene_env_bindings(tex_mgr_->default_black());

    skin_palette_.reserve(1024);
    opaque_draws_.reserve(512);
    alpha_draws_.reserve(128);
    fx_draws_.reserve(256);
    WARLOK_LOG_INFO("Renderer initialized (%ux%u, eyes=%u, msaa=%dx)",
                    width_, height_, eye_count_, static_cast<int>(msaa_));
    if (use_fdm_) {
        WARLOK_LOG_INFO("WARLOK_XR_FOVEATION renderer: the main pass takes a density map; its depth%s %s", msaa_ != VK_SAMPLE_COUNT_1_BIT ? " and MSAA colour" : "",
                        fdm_subsampled_ ? "are subsampled images, like the eye images" : "are not subsampled");
    }
    start_family_pipelines();   // if the material library came first
    return true;
}

bool Renderer::create_descriptors() {
    VkDescriptorPoolSize sizes[] = {
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 16 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16 },
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2048 },
    };
    VkDescriptorPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pci.maxSets = 1024;
    pci.poolSizeCount = 3;
    pci.pPoolSizes = sizes;
    if (vkCreateDescriptorPool(ctx_->device(), &pci, nullptr, &desc_pool_) != VK_SUCCESS) return false;

    // Set 0: SceneUBO + SkinSSBO + ShadowMap + environment (lat-long HDR, library materials)
    VkDescriptorSetLayoutBinding s_bindings[4]{};
    s_bindings[0] = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    s_bindings[1] = { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr };
    s_bindings[2] = { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    s_bindings[3] = { 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    VkDescriptorSetLayoutCreateInfo slci{};
    slci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    slci.bindingCount = 4;
    slci.pBindings = s_bindings;
    if (vkCreateDescriptorSetLayout(ctx_->device(), &slci, nullptr, &scene_set_layout_) != VK_SUCCESS) return false;

    // Set 1: Albedo + ORM/Lightmap/Aux
    VkDescriptorSetLayoutBinding m_bindings[2]{};
    m_bindings[0] = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    m_bindings[1] = { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    VkDescriptorSetLayoutCreateInfo mlci{};
    mlci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    mlci.bindingCount = 2;
    mlci.pBindings = m_bindings;
    if (vkCreateDescriptorSetLayout(ctx_->device(), &mlci, nullptr, &mat_set_layout_) != VK_SUCCESS) return false;

    VkDescriptorSetLayout set_layouts[2] = { scene_set_layout_, mat_set_layout_ };
    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = sizeof(PushData);

    VkPipelineLayoutCreateInfo plci{};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 2;
    plci.pSetLayouts = set_layouts;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    if (vkCreatePipelineLayout(ctx_->device(), &plci, nullptr, &pipe_layout_) != VK_SUCCESS) return false;
    return create_library_resources();
}

bool Renderer::create_library_resources() {
    // Set 1 for library materials: binding 0 = MatUboData, 1..5 = base, normal, rough/metal, light (UV1), aux.
    VkDescriptorPoolSize sizes[] = {
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1024 },
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 5120 },
    };
    VkDescriptorPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pci.maxSets = 1024;
    pci.poolSizeCount = 2;
    pci.pPoolSizes = sizes;
    if (vkCreateDescriptorPool(ctx_->device(), &pci, nullptr, &lib_pool_) != VK_SUCCESS) return false;

    VkDescriptorSetLayoutBinding b[6]{};
    b[0] = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    for (uint32_t i = 1; i < 6; ++i) b[i] = { i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    VkDescriptorSetLayoutCreateInfo lci{};
    lci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    lci.bindingCount = 6;
    lci.pBindings = b;
    if (vkCreateDescriptorSetLayout(ctx_->device(), &lci, nullptr, &lib_set_layout_) != VK_SUCCESS) return false;

    VkDescriptorSetLayout layouts[2] = { scene_set_layout_, lib_set_layout_ };
    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.size = sizeof(PushData);
    VkPipelineLayoutCreateInfo plci{};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 2;
    plci.pSetLayouts = layouts;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    return vkCreatePipelineLayout(ctx_->device(), &plci, nullptr, &lib_pipe_layout_) == VK_SUCCESS;
}

void Renderer::update_scene_env_bindings(TextureId env) {
    const TextureId id = (env != kInvalidTexture) ? env : tex_mgr_->default_black();
    if (id == scene_env_bound_) return;
    vkDeviceWaitIdle(ctx_->device());
    const Texture* t = tex_mgr_->get(id);
    VkDescriptorImageInfo info{ t->sampler, t->image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
        if (!frames_[i].scene_set) continue;
        VkWriteDescriptorSet w{};
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = frames_[i].scene_set;
        w.dstBinding = 3;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &info;
        vkUpdateDescriptorSets(ctx_->device(), 1, &w, 0, nullptr);
    }
    scene_env_bound_ = id;
}

void Renderer::set_material_library(const MaterialLibrary* lib) {
    mat_lib_ = lib;
    lib_sets_.assign(lib ? lib->size() : 0, VK_NULL_HANDLE);
    if (lib_ubo_.buffer) ctx_->destroy_buffer(lib_ubo_);
    if (lib && lib->size() > 0) {
        ctx_->create_buffer(static_cast<VkDeviceSize>(lib_ubo_stride_) * lib->size(), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                            VMA_MEMORY_USAGE_AUTO_PREFER_HOST, true, lib_ubo_);
    }
    start_family_pipelines();
}

bool Renderer::create_shadow_resources() {
    shadow_map_clear_ = false;   // a new image: the first frame's pass clears it, whether or not anything casts
    if (!ctx_->create_image(kShadowSize, kShadowSize, 1, 1, VK_SAMPLE_COUNT_1_BIT,
                            VK_FORMAT_D16_UNORM,
                            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                            VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_VIEW_TYPE_2D, shadow_img_)) {
        return false;
    }

    VkSamplerCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    sci.compareEnable = VK_TRUE;
    sci.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    if (vkCreateSampler(ctx_->device(), &sci, nullptr, &shadow_sampler_) != VK_SUCCESS) return false;

    VkAttachmentDescription depth_att{};
    depth_att.format = VK_FORMAT_D16_UNORM;
    depth_att.samples = VK_SAMPLE_COUNT_1_BIT;
    depth_att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth_att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depth_att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth_att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depth_att.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

    VkAttachmentReference depth_ref{ 0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.pDepthStencilAttachment = &depth_ref;

    VkSubpassDependency deps[2]{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    deps[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    VkRenderPassCreateInfo rpci{};
    rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpci.attachmentCount = 1;
    rpci.pAttachments = &depth_att;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    rpci.dependencyCount = 2;
    rpci.pDependencies = deps;
    if (vkCreateRenderPass(ctx_->device(), &rpci, nullptr, &shadow_rp_) != VK_SUCCESS) return false;

    VkFramebufferCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fci.renderPass = shadow_rp_;
    fci.attachmentCount = 1;
    fci.pAttachments = &shadow_img_.view;
    fci.width = kShadowSize;
    fci.height = kShadowSize;
    fci.layers = 1;
    return vkCreateFramebuffer(ctx_->device(), &fci, nullptr, &shadow_fb_) == VK_SUCCESS;
}

// The two images create_main_render_pass_and_targets makes, asked of the device with the subsampled flag: the usage, type
// and tiling are the ones it creates them with (a subsampled image must be 2D, optimally tiled, one mip level, not cube
// compatible: VUID-VkImageCreateInfo-flags-02565 to -02568).
bool Renderer::subsampled_targets_supported(VkPhysicalDevice phys, VkFormat color_format, uint32_t width, uint32_t height,
                                            uint32_t layers, VkSampleCountFlagBits samples) {
    auto supported = [&](VkFormat format, VkImageUsageFlags usage) {
        VkImageFormatProperties p{};
        if (vkGetPhysicalDeviceImageFormatProperties(phys, format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage,
                                                     VK_IMAGE_CREATE_SUBSAMPLED_BIT_EXT, &p) != VK_SUCCESS) return false;
        return (p.sampleCounts & samples) != 0 && p.maxArrayLayers >= layers && p.maxMipLevels >= 1 &&
               p.maxExtent.width >= width && p.maxExtent.height >= height;
    };
    if (!supported(kDepthFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT)) return false;
    if (samples != VK_SAMPLE_COUNT_1_BIT &&
        !supported(color_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT)) return false;
    return true;
}

bool Renderer::create_main_render_pass_and_targets() {
    const bool use_msaa = (msaa_ != VK_SAMPLE_COUNT_1_BIT);
    const VkImageViewType view_type = (eye_count_ == 2) ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    const VkImageLayout final_color_layout = (eye_count_ == 2)
                                                 ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                                                 : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    // The headset's subsampled layout (set_fragment_density_map): every image the density-map pass writes is a subsampled
    // one, as the eye images the runtime made are. 0 everywhere else, the desktop included.
    const VkImageCreateFlags target_flags = fdm_subsampled_ ? VK_IMAGE_CREATE_SUBSAMPLED_BIT_EXT : 0;

    if (!ctx_->create_image(width_, height_, 1, eye_count_, msaa_, depth_format_,
                            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
                            VK_IMAGE_ASPECT_DEPTH_BIT, view_type, depth_img_, true, target_flags)) {
        return false;
    }

    if (use_msaa) {
        if (!ctx_->create_image(width_, height_, 1, eye_count_, msaa_, color_format_,
                                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
                                VK_IMAGE_ASPECT_COLOR_BIT, view_type, msaa_color_img_, true, target_flags)) {
            return false;
        }
    }

    std::vector<VkAttachmentDescription> atts;
    VkAttachmentReference color_ref{};
    VkAttachmentReference depth_ref{};
    VkAttachmentReference resolve_ref{};

    if (use_msaa) {
        // 0: transient MSAA color, 1: transient MSAA depth, 2: resolve swapchain color
        VkAttachmentDescription c{};
        c.format = color_format_;
        c.samples = msaa_;
        c.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        c.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        c.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        c.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        c.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        c.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkAttachmentDescription d{};
        d.format = depth_format_;
        d.samples = msaa_;
        d.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        d.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        d.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        d.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        d.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        d.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentDescription r{};
        r.format = color_format_;
        r.samples = VK_SAMPLE_COUNT_1_BIT;
        r.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        r.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        r.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        r.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        r.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        r.finalLayout = final_color_layout;

        atts = { c, d, r };
        color_ref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        depth_ref = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        resolve_ref = { 2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    } else {
        // 0: swapchain color, 1: depth
        VkAttachmentDescription c{};
        c.format = color_format_;
        c.samples = VK_SAMPLE_COUNT_1_BIT;
        c.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        c.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        c.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        c.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        c.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        c.finalLayout = final_color_layout;

        VkAttachmentDescription d{};
        d.format = depth_format_;
        d.samples = VK_SAMPLE_COUNT_1_BIT;
        d.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        d.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        d.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        d.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        d.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        d.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        atts = { c, d };
        color_ref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        depth_ref = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    }

    // Foveation: the runtime's fragment density map (XR_FB_foveation_vulkan) as the last attachment; the main pass then shades
    // the periphery at the density the runtime's foveation level asks for (Unreal's PICO profile: level 3, dynamic).
    VkRenderPassFragmentDensityMapCreateInfoEXT fdm_ci{};
    if (use_fdm_) {
        VkAttachmentDescription f{};
        f.format = VK_FORMAT_R8G8_UNORM;
        f.samples = VK_SAMPLE_COUNT_1_BIT;
        f.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        f.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        f.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        f.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        f.initialLayout = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT;
        f.finalLayout = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT;
        fdm_ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_FRAGMENT_DENSITY_MAP_CREATE_INFO_EXT;
        fdm_ci.fragmentDensityMapAttachment = { static_cast<uint32_t>(atts.size()), VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT };
        atts.push_back(f);
    }

    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &color_ref;
    sub.pDepthStencilAttachment = &depth_ref;
    if (use_msaa) sub.pResolveAttachments = &resolve_ref;

    VkSubpassDependency dep{};
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    const uint32_t view_mask = (eye_count_ == 2) ? 0x3u : 0x1u;
    const uint32_t corr_mask = (eye_count_ == 2) ? 0x3u : 0x1u;
    VkRenderPassMultiviewCreateInfo mvci{};
    mvci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO;
    mvci.subpassCount = 1;
    mvci.pViewMasks = &view_mask;
    mvci.correlationMaskCount = 1;
    mvci.pCorrelationMasks = &corr_mask;

    VkRenderPassCreateInfo rpci{};
    rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpci.pNext = &mvci;
    if (use_fdm_) { fdm_ci.pNext = &mvci; rpci.pNext = &fdm_ci; }
    rpci.attachmentCount = static_cast<uint32_t>(atts.size());
    rpci.pAttachments = atts.data();
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    rpci.dependencyCount = 1;
    rpci.pDependencies = &dep;

    return vkCreateRenderPass(ctx_->device(), &rpci, nullptr, &main_rp_) == VK_SUCCESS;
}

// One pipeline of the main or shadow pass (create_pipelines, start_family_pipelines). It touches nothing but the device and
// the pipeline cache, so the worker that makes the per-family ones can call it while the frame thread draws.
VkPipeline Renderer::make_pipeline(const uint32_t* vs_code, size_t vs_sz, const uint32_t* fs_code, size_t fs_sz,
                                   VkRenderPass rp, VkSampleCountFlagBits samples, bool depth_write, bool blend, bool additive,
                                   bool depth_bias, bool has_color_att, VkPipelineLayout layout, bool cull_back) const {
    VkVertexInputBindingDescription vbind{};
    vbind.binding = 0;
    vbind.stride = sizeof(Vertex);
    vbind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription vattrs[8]{};
    vattrs[0] = { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, pos) };
    vattrs[1] = { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal) };
    vattrs[2] = { 2, 0, VK_FORMAT_R32G32_SFLOAT,    offsetof(Vertex, uv0) };
    vattrs[3] = { 3, 0, VK_FORMAT_R32G32_SFLOAT,    offsetof(Vertex, uv1) };
    vattrs[4] = { 4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, color) };
    vattrs[5] = { 5, 0, VK_FORMAT_R16G16B16A16_UINT,   offsetof(Vertex, joints) };
    vattrs[6] = { 6, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, weights) };
    vattrs[7] = { 7, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, tangent) };

    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &vbind;
    vi.vertexAttributeDescriptionCount = 8;
    vi.pVertexAttributeDescriptions = vattrs;

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp{};
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkDynamicState dstates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dstates;

    // The fill counter (set_overdraw_mode): the main pass's pipelines as they are, but for the fragment shader and blend.
    const bool count_fill = overdraw_mode_ && has_color_att;
    if (count_fill) { fs_code = spv::kOverdrawFrag; fs_sz = spv::kOverdrawFragBytes; blend = true; }
    VkShaderModule vmod = create_shader_module(ctx_->device(), vs_code, vs_sz);
    VkShaderModule fmod = create_shader_module(ctx_->device(), fs_code, fs_sz);
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vmod;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fmod;
    stages[1].pName = "main";

    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    // Both sides by default: figures and some 24 other materials are TwoSided in Unreal, and a mesh whose winding can't
    // be trusted (SubMesh::cull_ok) or a mirroring matrix must not lose its faces. cull_back is for the rest (E2): a
    // one-sided material on a trusted mesh, where Unreal culls too. Front = counter-clockwise: glTF's winding, which
    // the Y-flipped projection (desktop_xr_session.cpp, openxr_session.cpp) leaves as it is on screen.
    rs.cullMode = cull_back ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    rs.depthBiasEnable = depth_bias ? VK_TRUE : VK_FALSE;
    rs.depthBiasConstantFactor = depth_bias ? 1.5f : 0.0f;
    rs.depthBiasSlopeFactor = depth_bias ? 2.0f : 0.0f;

    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = samples;

    VkPipelineDepthStencilStateCreateInfo dss{};
    dss.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    dss.depthTestEnable = VK_TRUE;
    dss.depthWriteEnable = depth_write ? VK_TRUE : VK_FALSE;
    dss.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (blend) {
        cba.blendEnable = VK_TRUE;
        cba.colorBlendOp = VK_BLEND_OP_ADD;
        cba.alphaBlendOp = VK_BLEND_OP_ADD;
        if (count_fill) {
            cba.srcColorBlendFactor = cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            cba.srcAlphaBlendFactor = cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        } else if (additive) {
            cba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        } else {
            cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        }
    }
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = has_color_att ? 1u : 0u;
    cb.pAttachments = has_color_att ? &cba : nullptr;

    VkGraphicsPipelineCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pci.stageCount = 2;
    pci.pStages = stages;
    pci.pVertexInputState = &vi;
    pci.pInputAssemblyState = &ia;
    pci.pViewportState = &vp;
    pci.pRasterizationState = &rs;
    pci.pMultisampleState = &ms;
    pci.pDepthStencilState = &dss;
    pci.pColorBlendState = &cb;
    pci.pDynamicState = &ds;
    pci.layout = layout ? layout : pipe_layout_;
    pci.renderPass = rp;

    VkPipeline out = VK_NULL_HANDLE;
    vkCreateGraphicsPipelines(ctx_->device(), ctx_->pipeline_cache(), 1, &pci, nullptr, &out);
    vkDestroyShaderModule(ctx_->device(), vmod, nullptr);
    vkDestroyShaderModule(ctx_->device(), fmod, nullptr);
    return out;
}

bool Renderer::create_pipelines() {
    auto make_pipe = [&](const uint32_t* vs_code, size_t vs_sz,
                         const uint32_t* fs_code, size_t fs_sz,
                         VkRenderPass rp, VkSampleCountFlagBits samples,
                         bool depth_write, bool blend, bool additive, bool depth_bias,
                         bool has_color_att, VkPipelineLayout layout = VK_NULL_HANDLE, bool cull_back = false) -> VkPipeline {
        return make_pipeline(vs_code, vs_sz, fs_code, fs_sz, rp, samples, depth_write, blend, additive, depth_bias,
                             has_color_att, layout, cull_back);
    };

    pipe_shadow_ = make_pipe(spv::kShadowVert, spv::kShadowVertBytes,
                             spv::kShadowFrag, spv::kShadowFragBytes,
                             shadow_rp_, VK_SAMPLE_COUNT_1_BIT, true, false, false, true, false);
    // The fragment shaders that discard (kPbrSceneCutoutFrag, kLibSceneMaskedFrag) go only where a pixel can be cut out:
    // a discard in a shader that writes depth keeps the tile GPU from rejecting hidden pixels before shading them (E1).
    pipe_pbr_opaque_ = make_pipe(spv::kPbrSceneVert, spv::kPbrSceneVertBytes,
                                 spv::kPbrSceneCutoutFrag, spv::kPbrSceneCutoutFragBytes,
                                 main_rp_, msaa_, true, false, false, false, true);
    pipe_pbr_plain_ = make_pipe(spv::kPbrSceneVert, spv::kPbrSceneVertBytes,
                                spv::kPbrSceneFrag, spv::kPbrSceneFragBytes,
                                main_rp_, msaa_, true, false, false, false, true);
    pipe_pbr_alpha_ = make_pipe(spv::kPbrSceneVert, spv::kPbrSceneVertBytes,
                                spv::kPbrSceneCutoutFrag, spv::kPbrSceneCutoutFragBytes,
                                main_rp_, msaa_, false, true, false, false, true);
    pipe_ghost_hand_ = make_pipe(spv::kGhostHandVert, spv::kGhostHandVertBytes,
                                 spv::kGhostHandFrag, spv::kGhostHandFragBytes,
                                 main_rp_, msaa_, false, true, true, false, true);
    pipe_fx_alpha_ = make_pipe(spv::kFxQuadVert, spv::kFxQuadVertBytes,
                               spv::kFxQuadFrag, spv::kFxQuadFragBytes,
                               main_rp_, msaa_, false, true, false, false, true);
    pipe_fx_additive_ = make_pipe(spv::kFxQuadVert, spv::kFxQuadVertBytes,
                                  spv::kFxQuadFrag, spv::kFxQuadFragBytes,
                                  main_rp_, msaa_, false, true, true, false, true);
    pipe_lib_opaque_ = make_pipe(spv::kLibSceneVert, spv::kLibSceneVertBytes, spv::kLibSceneFrag, spv::kLibSceneFragBytes,
                                 main_rp_, msaa_, true, false, false, false, true, lib_pipe_layout_);
    pipe_lib_opaque_cull_ = make_pipe(spv::kLibSceneVert, spv::kLibSceneVertBytes, spv::kLibSceneFrag, spv::kLibSceneFragBytes,
                                      main_rp_, msaa_, true, false, false, false, true, lib_pipe_layout_, true);
    pipe_lib_masked_ = make_pipe(spv::kLibSceneVert, spv::kLibSceneVertBytes, spv::kLibSceneMaskedFrag, spv::kLibSceneMaskedFragBytes,
                                 main_rp_, msaa_, true, false, false, false, true, lib_pipe_layout_);
    pipe_lib_blend_ = make_pipe(spv::kLibSceneVert, spv::kLibSceneVertBytes, spv::kLibSceneFrag, spv::kLibSceneFragBytes,
                                main_rp_, msaa_, false, true, false, false, true, lib_pipe_layout_);
    pipe_lib_additive_ = make_pipe(spv::kLibSceneVert, spv::kLibSceneVertBytes, spv::kLibSceneFrag, spv::kLibSceneFragBytes,
                                   main_rp_, msaa_, false, true, true, false, true, lib_pipe_layout_);

    return pipe_shadow_ && pipe_pbr_opaque_ && pipe_pbr_plain_ && pipe_pbr_alpha_ &&
           pipe_ghost_hand_ && pipe_fx_alpha_ && pipe_fx_additive_;
}

void Renderer::start_family_pipelines() {
    // Once, when the pass and the library are both there. A kind is made for a module when one of the library's materials
    // of its families draws with it: an opaque one opaque, culled when it is one-sided, and blended (a fading item,
    // DrawItem::base_color.a under 1); a translucent one blended; an additive one additive. A masked one keeps the shared
    // masked pipeline, the only one with a discard.
    if (fam_thread_.joinable() || fam_ready_.load(std::memory_order_acquire) || !mat_lib_ || !main_rp_ || !lib_pipe_layout_) return;
    std::array<std::array<bool, kLibKinds>, kLibModules> want{};
    for (size_t i = 0; i < mat_lib_->size(); ++i) {
        const MaterialDef* md = mat_lib_->get(static_cast<int>(i));
        const int m = md ? lib_module(md->family) : -1;
        if (m < 0) continue;
        switch (md->blend) {
            case MatBlend::Opaque:
                want[m][kLibOpaque] = want[m][kLibBlend] = true;
                if (!md->two_sided) want[m][kLibCull] = true;
                break;
            case MatBlend::Translucent: want[m][kLibBlend] = true; break;
            case MatBlend::Additive: want[m][kLibAdditive] = true; break;
            case MatBlend::Masked: break;
        }
    }
    // A worker makes them, so the first frame doesn't wait for a driver to compile them (PICO's few seconds to the first
    // frame); the pipeline cache is written when it is done, so the next start finds them made (vk_context.cpp; an app on
    // the headset may be stopped without ever reaching shutdown, where it was written before).
    fam_thread_ = std::thread([this, want]() {
        const auto t0 = std::chrono::steady_clock::now();
        int made = 0;
        for (int m = 0; m < kLibModules; ++m) {
            for (int k = 0; k < kLibKinds; ++k) {
                if (!want[m][k]) continue;
                const bool blend = k == kLibBlend || k == kLibAdditive;
                pipe_lib_fam_[m][k] = make_pipeline(spv::kLibSceneVert, spv::kLibSceneVertBytes, kLibFamilySpv[m].code,
                                                    kLibFamilySpv[m].bytes, main_rp_, msaa_, !blend, blend, k == kLibAdditive,
                                                    false, true, lib_pipe_layout_, k == kLibCull);
                if (pipe_lib_fam_[m][k]) ++made;
            }
        }
        fam_made_ = made;
        fam_ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        fam_ready_.store(true, std::memory_order_release);
        ctx_->save_pipeline_cache();
        WARLOK_LOG_INFO("WARLOK_R_PIPELINES %d per-family library pipelines (%d modules) made in %.0f ms on a worker; pipeline cache "
                        "written", made, kLibModules, fam_ms_);
    });
}

void Renderer::wait_family_pipelines() {
    if (fam_thread_.joinable()) fam_thread_.join();
}

void Renderer::destroy_main_targets() {
    if (!ctx_ || !ctx_->device()) return;
    for (auto& kv : fb_cache_) {
        if (kv.second) vkDestroyFramebuffer(ctx_->device(), kv.second, nullptr);
    }
    fb_cache_.clear();
    ctx_->destroy_image(msaa_color_img_);
    ctx_->destroy_image(depth_img_);
}

bool Renderer::resize(uint32_t width, uint32_t height) {
    if (!ctx_ || !ctx_->device()) return false;
    width_ = std::max(width, 64u);
    height_ = std::max(height, 64u);
    vkDeviceWaitIdle(ctx_->device());
    wait_family_pipelines();   // the worker makes them against main_rp_, which goes now (the new pass is compatible)
    destroy_main_targets();
    if (main_rp_) { vkDestroyRenderPass(ctx_->device(), main_rp_, nullptr); main_rp_ = VK_NULL_HANDLE; }
    return create_main_render_pass_and_targets();
}

void Renderer::shutdown() {
    if (!ctx_ || !ctx_->device()) return;
    vkDeviceWaitIdle(ctx_->device());
    for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
        auto& f = frames_[i];
        ctx_->destroy_buffer(f.scene_ubo);
        ctx_->destroy_buffer(f.skin_ssbo);
        if (f.query_pool) vkDestroyQueryPool(ctx_->device(), f.query_pool, nullptr);
        if (f.fence) vkDestroyFence(ctx_->device(), f.fence, nullptr);
        if (f.img_avail) vkDestroySemaphore(ctx_->device(), f.img_avail, nullptr);
        if (f.render_done) vkDestroySemaphore(ctx_->device(), f.render_done, nullptr);
        f = {};
    }
    auto dp = [&](VkPipeline& p) { if (p) { vkDestroyPipeline(ctx_->device(), p, nullptr); p = VK_NULL_HANDLE; } };
    wait_family_pipelines();
    for (auto& row : pipe_lib_fam_) for (VkPipeline& p : row) dp(p);
    fam_ready_.store(false, std::memory_order_release);
    dp(pipe_shadow_); dp(pipe_pbr_opaque_); dp(pipe_pbr_plain_); dp(pipe_pbr_alpha_);
    dp(pipe_ghost_hand_); dp(pipe_fx_alpha_); dp(pipe_fx_additive_);
    dp(pipe_lib_opaque_); dp(pipe_lib_opaque_cull_); dp(pipe_lib_masked_); dp(pipe_lib_blend_); dp(pipe_lib_additive_);
    ctx_->destroy_buffer(lib_ubo_);
    lib_sets_.clear();
    if (lib_pipe_layout_) { vkDestroyPipelineLayout(ctx_->device(), lib_pipe_layout_, nullptr); lib_pipe_layout_ = VK_NULL_HANDLE; }
    if (lib_set_layout_) { vkDestroyDescriptorSetLayout(ctx_->device(), lib_set_layout_, nullptr); lib_set_layout_ = VK_NULL_HANDLE; }
    if (lib_pool_) { vkDestroyDescriptorPool(ctx_->device(), lib_pool_, nullptr); lib_pool_ = VK_NULL_HANDLE; }

    destroy_main_targets();
    if (main_rp_) { vkDestroyRenderPass(ctx_->device(), main_rp_, nullptr); main_rp_ = VK_NULL_HANDLE; }
    if (shadow_fb_) { vkDestroyFramebuffer(ctx_->device(), shadow_fb_, nullptr); shadow_fb_ = VK_NULL_HANDLE; }
    if (shadow_rp_) { vkDestroyRenderPass(ctx_->device(), shadow_rp_, nullptr); shadow_rp_ = VK_NULL_HANDLE; }
    if (shadow_sampler_) { vkDestroySampler(ctx_->device(), shadow_sampler_, nullptr); shadow_sampler_ = VK_NULL_HANDLE; }
    ctx_->destroy_image(shadow_img_);

    if (pipe_layout_) { vkDestroyPipelineLayout(ctx_->device(), pipe_layout_, nullptr); pipe_layout_ = VK_NULL_HANDLE; }
    if (mat_set_layout_) { vkDestroyDescriptorSetLayout(ctx_->device(), mat_set_layout_, nullptr); mat_set_layout_ = VK_NULL_HANDLE; }
    if (scene_set_layout_) { vkDestroyDescriptorSetLayout(ctx_->device(), scene_set_layout_, nullptr); scene_set_layout_ = VK_NULL_HANDLE; }
    if (desc_pool_) { vkDestroyDescriptorPool(ctx_->device(), desc_pool_, nullptr); desc_pool_ = VK_NULL_HANDLE; }
    mat_set_cache_.clear();
}

VkFramebuffer Renderer::get_or_create_framebuffer(VkImageView target_view, uint32_t w, uint32_t h, VkImageView fdm_view) {
    auto it = fb_cache_.find(target_view);
    if (it != fb_cache_.end()) return it->second;

    VkImageView atts[4]{};
    uint32_t count = 0;
    if (msaa_ != VK_SAMPLE_COUNT_1_BIT) {
        atts[0] = msaa_color_img_.view;
        atts[1] = depth_img_.view;
        atts[2] = target_view;
        count = 3;
    } else {
        atts[0] = target_view;
        atts[1] = depth_img_.view;
        count = 2;
    }
    if (use_fdm_) atts[count++] = fdm_view;   // the render pass's last attachment (create_main_render_pass_and_targets)
    VkFramebufferCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fci.renderPass = main_rp_;
    fci.attachmentCount = count;
    fci.pAttachments = atts;
    fci.width = w;
    fci.height = h;
    fci.layers = 1; // Multiview handles array layers!
    VkFramebuffer fb = VK_NULL_HANDLE;
    vkCreateFramebuffer(ctx_->device(), &fci, nullptr, &fb);
    fb_cache_[target_view] = fb;
    return fb;
}

VkDescriptorSet Renderer::get_material_set(TextureId albedo, TextureId orm) {
    TextureId a = (albedo != kInvalidTexture) ? albedo : tex_mgr_->default_white();
    TextureId b = (orm != kInvalidTexture) ? orm : tex_mgr_->default_orm();
    const uint64_t key = mat_key(a, b);
    auto it = mat_set_cache_.find(key);
    if (it != mat_set_cache_.end()) return it->second;

    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = desc_pool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &mat_set_layout_;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (vkAllocateDescriptorSets(ctx_->device(), &ai, &set) != VK_SUCCESS) {
        return mat_set_cache_.empty() ? VK_NULL_HANDLE : mat_set_cache_.begin()->second;
    }

    const Texture* ta = tex_mgr_->get(a);
    const Texture* tb = tex_mgr_->get(b);
    VkDescriptorImageInfo ia{ ta->sampler, ta->image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo ib{ tb->sampler, tb->image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet w[2]{};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = set;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[0].pImageInfo = &ia;

    w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[1].dstSet = set;
    w[1].dstBinding = 1;
    w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[1].pImageInfo = &ib;
    vkUpdateDescriptorSets(ctx_->device(), 2, w, 0, nullptr);

    mat_set_cache_[key] = set;
    return set;
}

namespace {

const MatTexture* first_tex(const MaterialDef& m, std::initializer_list<const char*> names) {
    for (const char* n : names) {
        if (const MatTexture* t = m.texture(n)) return t;
    }
    return nullptr;
}

float first_scalar(const MaterialDef& m, std::initializer_list<const char*> names, float def) {
    for (const char* n : names) {
        auto it = m.scalars.find(n);
        if (it != m.scalars.end()) return it->second;
    }
    return def;
}

glm::vec4 first_vector(const MaterialDef& m, std::initializer_list<const char*> names, const glm::vec4& def) {
    for (const char* n : names) {
        auto it = m.vectors.find(n);
        if (it != m.vectors.end()) return it->second;
    }
    return def;
}

} // namespace

// The five textures a library material binds, in binding order: base (sRGB), normal, rough/metal (linear), baked light on
// UV1, aux (emissive / smoke / mask). The one place that chooses them: get_library_set loads them at the material's first
// draw, and library_material_textures lists the same files so the asset loader can have them in before that draw (E8).
static void lib_tex_choice(const MaterialDef& m, const MatTexture* t[5]) {
    const MatTexture* t_base = first_tex(m, {"BaseTex", "Tex", "Art", "CardTex", "TileTex", "Texture"});
    const MatTexture* t_norm = first_tex(m, {"NormalTex"});
    const MatTexture* t_rm = first_tex(m, {"RMTex", "RoughTex"});
    const MatTexture* t_light = first_tex(m, {"LightTex"});
    const FxParams* fx = fx_params(m.family);
    if (fx) t_light = first_tex(m, {"NoiseTex"});   // the FX families read their noise from the light slot
    const bool duel_smoke = m.family == MatFamily::DuelSmoke;
    if (duel_smoke) t_base = first_tex(m, {"BackTex"});
    const MatTexture* t_aux = first_tex(m, {"EmissiveTex", "SmokeTex", "Mask", "NoiseTex", "FrameTex"});
    if (fx) t_aux = first_tex(m, {m.family == MatFamily::FxWater ? "WaveNormalTex" : "EmissiveTex"});
    t[0] = t_base; t[1] = t_norm; t[2] = t_rm; t[3] = t_light; t[4] = t_aux;
}

void library_material_textures(const MaterialDef& m, std::vector<LibTextureRef>& out) {
    const MatTexture* t[5];
    lib_tex_choice(m, t);
    for (const MatTexture* x : t) {
        if (x && !x->path.empty()) out.push_back({ x->path, x->kind == MatTexture::Kind::Srgb });
    }
}

VkDescriptorSet Renderer::get_library_set(int material) {
    if (!mat_lib_ || material < 0 || material >= static_cast<int>(lib_sets_.size()) || !lib_ubo_.mapped) return VK_NULL_HANDLE;
    VkDescriptorSet& set = lib_sets_[static_cast<size_t>(material)];
    if (set) return set;
    const MaterialDef& m = *mat_lib_->get(material);

    // This runs while the frame's commands are being recorded, after the texture manager's flush: a texture that still
    // has to be loaded here (the asset loader did not have it in: a "WARLOK_LOAD late" line) is submitted and waited for,
    // so it is complete for the draw it is bound to.
    TextureManager::ImmediateScope immediate_uploads(tex_mgr_);
    auto load = [&](const MatTexture* t, TextureId fallback) -> TextureId {
        if (!t || t->path.empty()) {
            if (t && t->kind == MatTexture::Kind::FlatNormal) return tex_mgr_->default_normal();
            return fallback;
        }
        const bool srgb = (t->kind == MatTexture::Kind::Srgb);
        TextureId id = tex_mgr_->load(t->path, srgb);
        if (id == kInvalidTexture) return fallback;
        if (t->clamp) tex_mgr_->set_clamp(id, true);
        return id;
    };
    const MatTexture* tsel[5];
    lib_tex_choice(m, tsel);
    const MatTexture* t_base = tsel[0];
    const MatTexture* t_norm = tsel[1];
    const MatTexture* t_rm = tsel[2];
    const MatTexture* t_light = tsel[3];
    const MatTexture* t_aux = tsel[4];
    const FxParams* fx = fx_params(m.family);
    const bool duel_smoke = m.family == MatFamily::DuelSmoke;
    const TextureId tex[5] = {
        load(t_base, tex_mgr_->default_white()),
        load(t_norm, tex_mgr_->default_normal()),
        load(t_rm, tex_mgr_->default_white()),
        load(t_light, tex_mgr_->default_white()),
        load(t_aux, tex_mgr_->default_black()),
    };
    int bits = 0;
    if (t_base && !t_base->path.empty()) bits |= 1;
    if (t_norm && !t_norm->path.empty()) bits |= 2;
    if (t_rm && !t_rm->path.empty()) bits |= 4;
    if (t_light && !t_light->path.empty()) bits |= 8;
    if (t_aux && !t_aux->path.empty()) bits |= 16;

    MatUboData u{};
    u.tint = first_vector(m, {"Tint", "Color"}, glm::vec4(1.0f));
    u.color1 = first_vector(m, {"EmissiveColor", "ReflTint", "SpecColor", "GlowColor", "RimColor", "SmokeColor"}, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
    u.s0 = glm::vec4(first_scalar(m, {"RoughScale", "Roughness"}, 1.0f), first_scalar(m, {"RoughAdd"}, 0.0f),
                     first_scalar(m, {"MetalScale", "Metallic"}, m.family == MatFamily::XRSet ? 0.0f : 1.0f),
                     first_scalar(m, {"Specular"}, 0.5f));
    u.s1 = glm::vec4(first_scalar(m, {"LMScale"}, 1.0f), first_scalar(m, {"ReflStrength", "Strength", "Glow", "Brightness", "Intensity"}, 1.0f),
                     first_scalar(m, {"BaseReflectFraction"}, 0.04f), first_scalar(m, {"EmissiveStrength"}, 0.0f));
    u.s2 = glm::vec4(first_scalar(m, {"UVScale", "TexScale"}, 1.0f), first_scalar(m, {"EmissivePulse"}, 0.0f),
                     first_scalar(m, {"EmissivePulseSpeed"}, 0.0f), first_scalar(m, {"RimStrength"}, 0.0f));
    u.info = glm::ivec4(static_cast<int>(m.family), static_cast<int>(m.blend), bits,
                        (m.two_sided ? 1 : 0) | (m.unlit ? 2 : 0));
    if (m.blend == MatBlend::Masked) u.s2.w = m.mask_clip; // masked families never use RimStrength
    if (m.family_name == "M_XRRealmGlow") u.info.w |= 4;    // BaseTex.r x vertex R x Color x Intensity (spec 12b)
    if (duel_smoke) {
        // M_PR_DuelSmoke: Color, BackTint; Amount, Base, Top, Veil; BackTilesU, BackAmt, Tiles2_0, Tiles3_4
        u.tint = m.vector("Color", glm::vec4(0.03f, 0.024f, 0.04f, 1.0f));
        u.color1 = m.vector("BackTint", glm::vec4(1.0f));
        u.s0 = glm::vec4(m.scalar("Amount", 1.8f), m.scalar("Base", 0.22f), m.scalar("Top", 0.25f), m.scalar("Veil", 1.2f));
        u.s1 = glm::vec4(m.scalar("BackTilesU", 1.0f), m.scalar("BackAmt", 0.6f), m.scalar("Tiles2_0", 2.0f), m.scalar("Tiles3_4", 3.4f));
    } else if (fx) {
        for (size_t i = 0; i < fx->sc.size() && i < 48; ++i) u.x[i / 4][i % 4] = m.scalar(fx->sc[i].first, fx->sc[i].second);
        for (size_t i = 0; i < fx->vc.size() && i < 12; ++i) u.x[12 + i] = glm::vec4(glm::vec3(m.vector(fx->vc[i].first, glm::vec4(fx->vc[i].second, 1.0f))), 1.0f);
    } else if (m.family == MatFamily::TileMarble) {
        // M_TileMarble (spec section 4): s0 Roughness, Specular, VeinScale, Warp; s1 Black/IvoryVeinSharp, FineSharp,
        // VeinAmt; s2 Black/IvoryFineAmt; color1 EmissiveColor x EmissiveStrength (w); x[] Ivory/Black Base, Vein, Fine.
        u.tint = m.vector("Tint", glm::vec4(1.0f, 0.97f, 0.92f, 1.0f));
        u.color1 = glm::vec4(glm::vec3(m.vector("EmissiveColor", glm::vec4(0.0f))), m.scalar("EmissiveStrength", 0.0f));
        u.s0 = glm::vec4(m.scalar("Roughness", 0.16f), m.scalar("Specular", 0.5f), m.scalar("VeinScale", 0.009f), m.scalar("Warp", 1.0f));
        u.s1 = glm::vec4(m.scalar("BlackVeinSharp", 40.0f), m.scalar("IvoryVeinSharp", 18.0f), m.scalar("FineSharp", 60.0f), m.scalar("VeinAmt", 0.9f));
        u.s2 = glm::vec4(m.scalar("BlackFineAmt", 0.12f), m.scalar("IvoryFineAmt", 0.35f), 0.0f, 0.0f);
        u.x[0] = m.vector("IvoryBase", glm::vec4(0.78f, 0.71f, 0.58f, 1.0f));
        u.x[1] = m.vector("IvoryVein", glm::vec4(0.30f, 0.25f, 0.19f, 1.0f));
        u.x[2] = m.vector("IvoryFine", glm::vec4(0.55f, 0.49f, 0.40f, 1.0f));
        u.x[3] = m.vector("BlackBase", glm::vec4(0.012f, 0.011f, 0.013f, 1.0f));
        u.x[4] = m.vector("BlackVein", glm::vec4(0.50f, 0.50f, 0.52f, 1.0f));
        u.x[5] = m.vector("BlackFine", glm::vec4(0.14f, 0.14f, 0.15f, 1.0f));
    } else if (m.family == MatFamily::TileTopWorld) {
        // M_TileTopWorldV2 (spec section 5): Tint; s0 Roughness (x RoughTex), Specular (w); s2.x TexScale.
        u.s0 = glm::vec4(m.scalar("Roughness", 0.16f), 0.0f, 0.0f, m.scalar("Specular", 0.5f));
        u.s2 = glm::vec4(m.scalar("TexScale", 1.0f / 260.0f), 0.0f, 0.0f, 0.0f);
    } else if (m.family == MatFamily::DuelFloor) {
        // M_XRDuelFloor (the translucent "floorfade"): Tint; Tiles, Bright, SmokeAmt, SmokeBase; Sharp, Tiles3_0
        u.s0 = glm::vec4(m.scalar("Tiles", 14.0f), m.scalar("Bright", 0.55f), m.scalar("SmokeAmt", 0.7f), m.scalar("SmokeBase", 0.55f));
        u.s1 = glm::vec4(m.scalar("Sharp", 1.3f), m.scalar("Tiles3_0", 3.0f), 0.0f, 0.0f);
    }
    std::memcpy(static_cast<uint8_t*>(lib_ubo_.mapped) + static_cast<size_t>(material) * lib_ubo_stride_, &u, sizeof(u));

    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = lib_pool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &lib_set_layout_;
    if (vkAllocateDescriptorSets(ctx_->device(), &ai, &set) != VK_SUCCESS) {
        set = VK_NULL_HANDLE;
        return VK_NULL_HANDLE;
    }
    VkDescriptorBufferInfo bi{ lib_ubo_.buffer, static_cast<VkDeviceSize>(material) * lib_ubo_stride_, sizeof(MatUboData) };
    VkDescriptorImageInfo ii[5];
    VkWriteDescriptorSet w[6]{};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = set;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w[0].pBufferInfo = &bi;
    for (uint32_t i = 0; i < 5; ++i) {
        const Texture* t = tex_mgr_->get(tex[i]);
        ii[i] = { t->sampler, t->image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        w[i + 1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i + 1].dstSet = set;
        w[i + 1].dstBinding = i + 1;
        w[i + 1].descriptorCount = 1;
        w[i + 1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[i + 1].pImageInfo = &ii[i];
    }
    vkUpdateDescriptorSets(ctx_->device(), 6, w, 0, nullptr);
    return set;
}

void Renderer::begin_frame(const FrameCamera& cam, const SceneLighting& lighting) {
    cur_cam_ = cam;
    cur_light_ = lighting;
    skin_palette_.clear();
    opaque_draws_.clear();
    opaque_cat_.clear();
    alpha_cat_.clear();
    fx_cat_.clear();
    ghost_cat_.clear();
    alpha_draws_.clear();
    ghost_draws_.clear();
    fx_draws_.clear();
    last_stats_ = stats_;
    stats_.draw_calls = 0;
    stats_.shadow_draws = stats_.lib_draws = stats_.pbr_draws = stats_.fx_draws = stats_.other_draws = 0;
    stats_.culled_draws = stats_.discard_draws = stats_.blend_draws = stats_.render_passes = 0;
    stats_.triangles = 0;
    stats_.skinned_joints = 0;
}

int32_t Renderer::push_skin_matrices(const glm::mat4* matrices, uint32_t count) {
    if (!matrices || count == 0) return -1;
    if (skin_palette_.size() + count > kMaxSkinMatrices) return -1;
    int32_t base = static_cast<int32_t>(skin_palette_.size());
    skin_palette_.insert(skin_palette_.end(), matrices, matrices + count);
    stats_.skinned_joints = static_cast<uint32_t>(skin_palette_.size());
    return base;
}

float Renderer::view_depth(const glm::vec3& p) const {
    // View-space depth from the midpoint of the eyes: the mean of the two eyes' own depths (their view axes are parallel,
    // or nearly), which is linear in the position.
    auto z = [&](int e) {
        const glm::mat4& v = cur_cam_.view[e];
        return -(v[0][2] * p.x + v[1][2] * p.y + v[2][2] * p.z + v[3][2]);
    };
    return cur_cam_.eye_count >= 2 ? 0.5f * (z(0) + z(1)) : z(0);
}

void Renderer::plan_opaque_order() {
    opaque_order_.clear();
    // An assembly (the case, the table set, the board) is parts that meet in shared planes, where the draw that comes first
    // or last wins the tie. Sorted part by part, that winner would change as the head moves and a seam would flicker. So an
    // assembly keeps the order its parts were submitted in and sorts as one thing, at its farthest part: it lies under what
    // stands on it. Everything else (cards, pieces, props, hands) sorts one by one.
    float group_depth[kCatCount];
    bool group_any[kCatCount] = {};
    for (uint32_t i = 0; i < opaque_draws_.size(); ++i) {
        const uint8_t c = opaque_cat_[i];
        if (!assembly_category(c)) continue;
        group_depth[c] = group_any[c] ? std::max(group_depth[c], opaque_depth_[i]) : opaque_depth_[i];
        group_any[c] = true;
    }
    auto unit_depth = [&](uint32_t item, float own) {
        const uint8_t c = opaque_cat_[item];
        return assembly_category(c) && group_any[c] ? group_depth[c] : own;
    };
    for (uint32_t b = 0; b < lib_batches_.size(); ++b) {
        const uint32_t first = lib_batches_[b].first_index;
        opaque_order_.push_back({ unit_depth(first, lib_batches_[b].depth), b, true, background_item(first) });
    }
    for (uint32_t i = 0; i < opaque_draws_.size(); ++i) {
        if (!lib_batched_[i]) opaque_order_.push_back({ unit_depth(i, opaque_depth_[i]), i, false, background_item(i) });
    }
    // Without the sort this is the order the frame was drawn in before: the batches, then the items as submitted. The sort
    // is stable, so the parts of an assembly (one depth) stay in that order too.
    if (!tile_gpu(kTileSortOpaque)) return;
    std::stable_sort(opaque_order_.begin(), opaque_order_.end(), [](const OpaqueUnit& a, const OpaqueUnit& b) {
        if (a.background != b.background) return !a.background;
        return a.depth < b.depth;
    });
}

void Renderer::plan_lib_batches() {
    lib_batches_.clear();
    lib_batched_.assign(opaque_draws_.size(), 0);
    opaque_depth_.resize(opaque_draws_.size());
    opaque_mirror_.resize(opaque_draws_.size());
    for (size_t i = 0; i < opaque_draws_.size(); ++i) {
        const DrawItem& d = opaque_draws_[i];
        const Mesh* m = mesh_mgr_->get(d.mesh);
        opaque_depth_[i] = view_depth(m ? glm::vec3(d.model * glm::vec4((m->bounds_min + m->bounds_max) * 0.5f, 1.0f)) : glm::vec3(d.model[3]));
        opaque_mirror_[i] = glm::determinant(glm::mat3(d.model)) < 0.0f ? 1 : 0;
    }
    if (!mat_lib_) return;
    const bool sorted = tile_gpu(kTileSortOpaque);
    // An item can be instanced when every primitive draws with an opaque library material and nothing per item but its matrix
    // differs from the others in its batch.
    auto instanceable = [&](const DrawItem& d) {
        if (!d.use_mesh_materials || d.skin_offset >= 0 || d.base_color.a < 0.999f) return false;
        const Mesh* m = mesh_mgr_->get(d.mesh);
        if (!m || m->index_count == 0) return false;
        for (size_t si = 0; si < m->submeshes.size(); ++si) {
            int mat = m->submeshes[si].material;
            if (d.material_overrides && si < d.material_overrides->size() && (*d.material_overrides)[si] >= 0) mat = (*d.material_overrides)[si];
            const MaterialDef* md = mat >= 0 ? mat_lib_->get(mat) : nullptr;
            if (!md || md->blend == MatBlend::Translucent || md->blend == MatBlend::Additive) return false;
            if (md->blend == MatBlend::Masked && tile_gpu(kTileNoDiscard)) return false;   // drawn after the opaque, one by one
        }
        return true;
    };
    auto same = [](const DrawItem& a, const DrawItem& b) {
        return a.mesh == b.mesh && a.material_overrides == b.material_overrides && a.base_color == b.base_color &&
               a.glow_scale == b.glow_scale && a.rim_color == b.rim_color && a.rim_strength == b.rim_strength && a.uv_scale == b.uv_scale;
    };
    std::vector<uint32_t> order;
    order.reserve(opaque_draws_.size());
    for (uint32_t i = 0; i < opaque_draws_.size(); ++i) if (instanceable(opaque_draws_[i])) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
        const DrawItem& x = opaque_draws_[a];
        const DrawItem& y = opaque_draws_[b];
        if (x.mesh != y.mesh) return x.mesh < y.mesh;
        return x.material_overrides < y.material_overrides;
    });
    std::vector<glm::mat4> mats;
    for (size_t i = 0; i < order.size();) {
        size_t j = i + 1;
        // the run with this mesh and overrides; within it, the items the first matches exactly
        while (j < order.size() && opaque_draws_[order[j]].mesh == opaque_draws_[order[i]].mesh &&
               opaque_draws_[order[j]].material_overrides == opaque_draws_[order[i]].material_overrides) ++j;
        std::vector<uint8_t> taken(j - i, 0);
        for (size_t a = i; a < j; ++a) {
            if (taken[a - i]) continue;
            mats.clear();
            std::vector<uint32_t> members;
            for (size_t b = a; b < j; ++b) {
                // a batch is one draw, so its items are all of one category (the sort goes by it: background last, an
                // assembly as one thing) and all mirrored (drawn with both sides) or none is
                if (!taken[b - i] && same(opaque_draws_[order[a]], opaque_draws_[order[b]]) &&
                    (!sorted || opaque_cat_[order[a]] == opaque_cat_[order[b]]) &&
                    opaque_mirror_[order[a]] == opaque_mirror_[order[b]]) { taken[b - i] = 1; members.push_back(order[b]); }
            }
            if (members.size() < 2) continue;
            // the instances of a batch near to far too, and the batch sorted by their mean depth
            if (sorted) std::stable_sort(members.begin(), members.end(), [&](uint32_t x, uint32_t y) { return opaque_depth_[x] < opaque_depth_[y]; });
            float depth = 0.0f;
            for (uint32_t k : members) { mats.push_back(opaque_draws_[k].model); depth += opaque_depth_[k]; }
            const int32_t base = push_skin_matrices(mats.data(), static_cast<uint32_t>(mats.size()));
            if (base < 0) return;   // the buffer is full: the rest draw one by one
            for (uint32_t k : members) lib_batched_[k] = 1;
            lib_batches_.push_back({ &opaque_draws_[members[0]], base, static_cast<uint32_t>(members.size()), members[0],
                                     depth / static_cast<float>(members.size()) });
        }
        i = j;
    }
}

void Renderer::submit_mesh(const DrawItem& item) {
    if (item.mesh == kInvalidMesh || probe_hidden()) return;
    if (item.transparent) {
        alpha_draws_.push_back(item);
        alpha_cat_.push_back(static_cast<uint8_t>(draw_category_));
    } else {
        opaque_draws_.push_back(item);
        opaque_cat_.push_back(static_cast<uint8_t>(draw_category_));
        // Only the pieces cast, as Unreal's XR controller has it (DrawItem::cast_shadow).
        if (item.cast_shadow && draw_category_ != kCatFigures && tile_gpu(kTilePieceShadows)) opaque_draws_.back().cast_shadow = false;
    }
}

void Renderer::submit_ghost_hand(const GhostHandDraw& item) {
    if (item.mesh == kInvalidMesh || probe_hidden()) return;
    ghost_draws_.push_back(item);
    ghost_cat_.push_back(static_cast<uint8_t>(draw_category_));
}

void Renderer::submit_fx_quad(const FxQuadDraw& item) {
    if (probe_hidden()) return;
    fx_draws_.push_back(item);
    fx_cat_.push_back(static_cast<uint8_t>(draw_category_));
}

void Renderer::record_frame_commands(VkCommandBuffer cmd, FrameSync& fs, VkFramebuffer fb, uint32_t w, uint32_t h) {
    // Upload SceneUBO + SkinSSBO
    SceneUboData ubo{};
    ubo.viewProj[0] = cur_cam_.proj[0] * cur_cam_.view[0];
    ubo.viewProj[1] = (cur_cam_.eye_count >= 2) ? (cur_cam_.proj[1] * cur_cam_.view[1]) : ubo.viewProj[0];
    ubo.eyePos[0] = glm::vec4(cur_cam_.eye_pos[0], 1.0f);
    ubo.eyePos[1] = glm::vec4(cur_cam_.eye_pos[(cur_cam_.eye_count >= 2) ? 1 : 0], 1.0f);

    // Shadow orthographic frustum tightly focused on 40cm tabletop board
    const glm::vec3 sdir = glm::normalize(cur_light_.sun_dir);
    const glm::mat4 sview = glm::lookAt(cur_light_.shadow_focus + sdir * 2.0f, cur_light_.shadow_focus, glm::vec3(0, 1, 0));
    const float sh = cur_light_.shadow_half_extent;
    glm::mat4 sproj = glm::orthoRH_ZO(-sh, sh, -sh, sh, 0.2f, 4.5f);
    sproj[1][1] *= -1.0f;
    ubo.shadowViewProj = sproj * sview;

    ubo.sunDirIntensity = glm::vec4(sdir, cur_light_.sun_intensity);
    ubo.sunColor = glm::vec4(cur_light_.sun_color, cur_light_.ambient_scale);
    ubo.spotPosRadius = glm::vec4(cur_light_.spot_pos, cur_light_.spot_inv_sq);
    ubo.spotDirCos = glm::vec4(glm::normalize(cur_light_.spot_dir), cur_light_.spot_cos);
    ubo.spotColor = glm::vec4(cur_light_.spot_color, cur_light_.spot_intensity);
    ubo.skySH0 = glm::vec4(cur_light_.sky_sh0, cur_light_.env_reflect);
    ubo.skySH1 = glm::vec4(cur_light_.sky_sh1, 0.0f);
    ubo.skySH2 = glm::vec4(cur_light_.sky_sh2, 0.0f);
    ubo.params = glm::vec4(cur_cam_.time_sec, cur_light_.figure_rough_min, cur_light_.figure_metal_scale, cur_light_.shadow_strength);
    for (int i = 0; i < 9; ++i) ubo.sh9[i] = cur_light_.sky_sh9[i];
    update_scene_env_bindings(cur_light_.env_tex);
    ubo.envParams = glm::vec4(cur_light_.env_mips, cur_light_.sky_intensity, cur_light_.env_tex != kInvalidTexture ? 1.0f : 0.0f, 0.0f);
    ubo.lampPos = glm::vec4(cur_light_.lamp_pos, cur_light_.lamp_radius);
    ubo.lampDir = glm::vec4(glm::normalize(cur_light_.lamp_dir), cur_light_.lamp_cos_outer);
    ubo.lampColor = glm::vec4(cur_light_.lamp_color, cur_light_.lamp_cos_inner);
    for (int i = 0; i < 4; ++i) ubo.fake[i] = cur_light_.fake[i];
    ubo.ueFromWorld = cur_light_.ue_from_world;
    ubo.probe = glm::vec4((probe_shader_flags_ & 1u) ? 1.0f : 0.0f, (probe_shader_flags_ & 2u) ? 1.0f : 0.0f, 0.0f, 0.0f);
    std::memcpy(fs.scene_ubo.mapped, &ubo, sizeof(ubo));

    plan_lib_batches();   // appends the batches' matrices to the palette, so before it goes up
    plan_opaque_order();
    if (g_log_order > 0 && --g_log_order == 0) {
        static const char* const kCatNames[kCatCount] = { "other", "hall", "set", "room", "board", "figures", "props", "cards", "panels", "hands", "case" };
        WARLOK_LOG_INFO("OPAQUE ORDER: %zu draws (%zu items, %zu batches), TileGpu %d; the frame before: %u library and %u PBR draws, %u back-face "
                        "culled, %u opaque through a shader that discards, %u shadow draws", opaque_order_.size(), opaque_draws_.size(),
                        lib_batches_.size(), g_tile_gpu, last_stats_.lib_draws, last_stats_.pbr_draws, last_stats_.culled_draws,
                        last_stats_.discard_draws, last_stats_.shadow_draws);
        for (size_t k = 0; k < opaque_order_.size(); ++k) {
            const OpaqueUnit& u = opaque_order_[k];
            const uint32_t item = u.batch ? lib_batches_[u.index].first_index : u.index;
            WARLOK_LOG_INFO("OPAQUE %3zu  depth %7.3f m  %-7s %s mesh %u x%u", k, u.depth, kCatNames[opaque_cat_[item] < kCatCount ? opaque_cat_[item] : 0],
                            u.background ? "background" : "          ", opaque_draws_[item].mesh, u.batch ? lib_batches_[u.index].count : 1u);
        }
    }
    if (!skin_palette_.empty()) {
        std::memcpy(fs.skin_ssbo.mapped, skin_palette_.data(), skin_palette_.size() * sizeof(glm::mat4));
    }

    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);

    // The pages and card faces repainted since the last frame go up here, in the frame's own commands (no submit of
    // their own, no wait: TextureManager::update_dynamic_rgba8).
    if (tex_mgr_) tex_mgr_->flush_dynamic_updates(cmd, frame_idx_);

    vkCmdResetQueryPool(cmd, fs.query_pool, 0, 2);
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, fs.query_pool, 0);

    // --- Pass 1: 1-cascade Piece Shadow Pass --- (the perf probe may skip it: the map keeps its last frame)
    // With no caster (every screen but a duel) the pass isn't begun at all: the map stays as its last clear left it, the far
    // plane everywhere, so every lookup says lit. It is cleared once after the last caster goes, and on the first frame.
    bool shadow_casters = false;
    for (const auto& d : opaque_draws_) {
        if (d.cast_shadow) { shadow_casters = true; break; }
    }
    const bool shadow_idle = !shadow_casters && shadow_map_clear_ && tile_gpu(kTilePieceShadows);
    if (!probe_skip_shadow_ && !shadow_idle) {
        VkClearValue clear_d{};
        clear_d.depthStencil = { 1.0f, 0 };
        VkRenderPassBeginInfo rpi{};
        rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpi.renderPass = shadow_rp_;
        rpi.framebuffer = shadow_fb_;
        rpi.renderArea = { {0, 0}, {kShadowSize, kShadowSize} };
        rpi.clearValueCount = 1;
        rpi.pClearValues = &clear_d;
        vkCmdBeginRenderPass(cmd, &rpi, VK_SUBPASS_CONTENTS_INLINE);
        stats_.render_passes++;

        VkViewport vp{ 0, 0, static_cast<float>(kShadowSize), static_cast<float>(kShadowSize), 0.0f, 1.0f };
        VkRect2D sc{ {0, 0}, {kShadowSize, kShadowSize} };
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_shadow_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_layout_, 0, 1, &fs.scene_set, 0, nullptr);

        for (const auto& d : opaque_draws_) {
            if (!d.cast_shadow) continue;
            const Mesh* m = mesh_mgr_->get(d.mesh);
            if (!m || m->index_count == 0) continue;
            VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &m->vertex_buf.buffer, &off);
            vkCmdBindIndexBuffer(cmd, m->index_buf.buffer, 0, VK_INDEX_TYPE_UINT32);
            PushData pc{};
            pc.model = d.model;
            pc.extra.x = static_cast<float>(d.skin_offset);
            vkCmdPushConstants(cmd, pipe_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
            vkCmdDrawIndexed(cmd, m->index_count, 1, 0, 0, 0);
            stats_.draw_calls++; stats_.shadow_draws++;
            stats_.triangles += m->index_count / 3;
        }
        vkCmdEndRenderPass(cmd);
        shadow_map_clear_ = !shadow_casters;
    }

    // --- Pass 2: Main Stereo/Mono Multiview Forward Pass ---
    {
        VkClearValue clears[3]{};
        clears[0].color = {{ cur_cam_.clear_color.r, cur_cam_.clear_color.g, cur_cam_.clear_color.b, cur_cam_.clear_color.a }};
        if (overdraw_mode_) clears[0].color = {{ 0.0f, 0.0f, 0.0f, 0.0f }};   // the fill counter starts every pixel at nothing
        clears[1].depthStencil = { 1.0f, 0 };
        clears[2].color = clears[0].color;

        VkRenderPassBeginInfo rpi{};
        rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpi.renderPass = main_rp_;
        rpi.framebuffer = fb;
        rpi.renderArea = { {0, 0}, {w, h} };
        rpi.clearValueCount = (msaa_ != VK_SAMPLE_COUNT_1_BIT) ? 3u : 2u;
        rpi.pClearValues = clears;
        vkCmdBeginRenderPass(cmd, &rpi, VK_SUBPASS_CONTENTS_INLINE);
        stats_.render_passes++;

        VkViewport vp{ 0, 0, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f };
        VkRect2D sc{ {0, 0}, {w, h} };
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_layout_, 0, 1, &fs.scene_set, 0, nullptr);

        lib_blend_queue_.clear();
        const glm::vec3 eye0 = cur_cam_.eye_pos[0];
        VkPipeline bound = VK_NULL_HANDLE;
        // The pipeline for an opaque primitive: back faces culled when its material is one-sided in Unreal, its mesh's
        // winding can be trusted and its matrix doesn't mirror (which would turn the winding over); else both sides.
        // A masked material goes through the shader that discards (both sides: the two there are, are two-sided); so does
        // everything with kTileNoDiscard out, which is how the frame was drawn before.
        // -1 is the masked pipeline.
        auto lib_opaque_kind = [&](const MaterialDef& md, const SubMesh& sm, bool mirrored) -> int {
            if (md.blend == MatBlend::Masked || !tile_gpu(kTileNoDiscard)) return -1;
            const bool cull = tile_gpu(kTileCullBack) && !md.two_sided && sm.cull_ok && !mirrored;
            return cull ? kLibCull : kLibOpaque;
        };
        // The pipeline of a kind: the material's family's own (kTileFamilyShaders) once the worker has made them, else the
        // shared one: the same code, so the same picture but for the driver's rounding (a level or two at a few pixels).
        if (!fam_logged_ && fam_ready_.load(std::memory_order_acquire)) {
            fam_logged_ = true;
            WARLOK_LOG_INFO("WARLOK_R_PIPELINES the per-family library pipelines draw from this frame on (warlok.R.TileGpu bit 16 %s)",
                            tile_gpu(kTileFamilyShaders) ? "on" : "off");
        }
        const bool fam_on = tile_gpu(kTileFamilyShaders) && fam_ready_.load(std::memory_order_acquire);
        auto lib_pipe = [&](const MaterialDef& md, int kind) {
            if (kind < 0) return pipe_lib_masked_;
            const VkPipeline shared = kind == kLibCull ? pipe_lib_opaque_cull_ : kind == kLibBlend ? pipe_lib_blend_
                                    : kind == kLibAdditive ? pipe_lib_additive_ : pipe_lib_opaque_;
            const int m = fam_on ? lib_module(md.family) : -1;
            return (m >= 0 && pipe_lib_fam_[m][kind]) ? pipe_lib_fam_[m][kind] : shared;
        };
        bool defer_masked = false;   // while the opaque draws go down: a masked primitive waits in lib_masked_queue_
        // The fill counter's weights for a draw: nothing when only another part is being counted.
        bool od_silent = false;   // the floor's first time through the opaque draws: depth only
        od_draws_.clear();
        // shader: a library family, or kOdPbr and on. Every draw the counter sees is listed (overdraw_draws), in order.
        auto od_weights = [&](uint8_t cat, const ShaderCost& c, int shader, bool blended, uint32_t tris, const char* what) {
            if (od_silent) return glm::vec4(0.0f);
            const int serial = static_cast<int>(od_draws_.size());
            od_draws_.push_back({ cat, shader, blended, tris, what ? what : "" });
            if (overdraw_part_ >= 0 && static_cast<int>(cat) != overdraw_part_) return glm::vec4(0.0f);
            if (overdraw_shader_ >= 0 && shader != overdraw_shader_) return glm::vec4(0.0f);
            if (overdraw_blend_ >= 0 && (blended ? 1 : 0) != overdraw_blend_) return glm::vec4(0.0f);
            if (overdraw_serial_ >= 0 && serial != overdraw_serial_) return glm::vec4(0.0f);
            return glm::vec4(1.0f, c.instr * 0.001f, c.tex, c.transc);
        };
        auto item_cat = [&](const DrawItem& d) -> uint8_t {
            const DrawItem* p = &d;
            if (!opaque_draws_.empty() && p >= opaque_draws_.data() && p < opaque_draws_.data() + opaque_draws_.size()) return opaque_cat_[static_cast<size_t>(p - opaque_draws_.data())];
            if (!alpha_draws_.empty() && p >= alpha_draws_.data() && p < alpha_draws_.data() + alpha_draws_.size()) return alpha_cat_[static_cast<size_t>(p - alpha_draws_.data())];
            return 0;
        };
        auto od_lib_cost = [&](const MaterialDef& md) {
            const size_t f = static_cast<size_t>(md.family);
            return f < od_lib_.size() ? od_lib_[f] : ShaderCost{};
        };
        auto slot_material = [](const DrawItem& d, const SubMesh& sm, size_t si) {
            if (d.material_overrides && si < d.material_overrides->size() && (*d.material_overrides)[si] >= 0) return (*d.material_overrides)[si];
            return sm.material;
        };
        auto lib_blended = [](const DrawItem& d, const MaterialDef& md) {
            return md.blend == MatBlend::Translucent || md.blend == MatBlend::Additive || d.base_color.a < 0.999f;
        };
        auto queue_blended = [&](const DrawItem& d, const Mesh* m, const SubMesh& sm) {
            const glm::vec3 c = glm::vec3(d.model * glm::vec4((m->bounds_min + m->bounds_max) * 0.5f, 1.0f));
            lib_blend_queue_.push_back({ &d, &sm, glm::dot(c - eye0, c - eye0) });
        };
        // One primitive with its Unreal material (MaterialLibrary). Blended ones wait for the sorted pass below: kQueue puts
        // one in that pass's queue, kSkip leaves it out (it is queued already), kDraw is that pass drawing it.
        enum BlendedDo { kQueue, kSkip, kDraw };
        auto draw_lib_submesh = [&](const DrawItem& d, const Mesh* m, const SubMesh& sm, int mat, BlendedDo blended_do) -> bool {
            const MaterialDef* md = mat_lib_ ? mat_lib_->get(mat) : nullptr;
            if (!md) return false;
            const bool blended = lib_blended(d, *md);
            if (blended && blended_do != kDraw) {
                if (blended_do == kQueue) queue_blended(d, m, sm);
                return true;
            }
            if (!blended && defer_masked && md->blend == MatBlend::Masked) {
                lib_masked_queue_.push_back({ &d, &sm, 0.0f });
                return true;
            }
            VkDescriptorSet mset = get_library_set(mat);
            if (!mset) return false;
            const int kind = !blended ? lib_opaque_kind(*md, sm, glm::determinant(glm::mat3(d.model)) < 0.0f)
                                      : (md->blend == MatBlend::Additive ? kLibAdditive : kLibBlend);
            VkPipeline p = lib_pipe(*md, kind);
            if (p != bound) { vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p); bound = p; }
            if (kind == kLibCull) stats_.culled_draws++;
            if (kind < 0) stats_.discard_draws++;
            if (blended) stats_.blend_draws++;
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, lib_pipe_layout_, 0, 1, &fs.scene_set, 0, nullptr);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, lib_pipe_layout_, 1, 1, &mset, 0, nullptr);
            PushData pc{};
            pc.model = d.model;
            pc.baseColor = d.base_color;
            pc.pbrParams = { d.glow_scale, 0.0f, 0.0f, 0.0f };
            pc.rimEmissive = glm::vec4(d.rim_color, d.rim_strength);
            pc.extra = { static_cast<float>(d.skin_offset), d.uv_scale, 0.0f, 0.0f };
            if (overdraw_mode_) pc.baseColor = od_weights(item_cat(d), od_lib_cost(*md), static_cast<int>(md->family), blended, sm.index_count / 3, md->path.c_str());
            vkCmdPushConstants(cmd, lib_pipe_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
            vkCmdDrawIndexed(cmd, sm.index_count, 1, sm.first_index, sm.vertex_offset, 0);
            stats_.draw_calls++; stats_.lib_draws++;
            stats_.triangles += sm.index_count / 3;
            return true;
        };

        // One item: each primitive with its library material, or else through the PBR pipeline given.
        auto draw_item = [&](const DrawItem& d, VkPipeline pipe, BlendedDo blended_do) {
            const Mesh* m = mesh_mgr_->get(d.mesh);
            if (!m || m->index_count == 0) return;
            VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &m->vertex_buf.buffer, &off);
            vkCmdBindIndexBuffer(cmd, m->index_buf.buffer, 0, VK_INDEX_TYPE_UINT32);
            for (size_t si = 0; si < m->submeshes.size(); ++si) {
                const auto& sm = m->submeshes[si];
                if (sm.index_count == 0) continue;
                if (d.use_mesh_materials && mat_lib_) {
                    const int mat = slot_material(d, sm, si);
                    if (mat >= 0 && draw_lib_submesh(d, m, sm, mat, blended_do)) continue;
                }
                TextureId a = (d.albedo_override != kInvalidTexture) ? d.albedo_override : sm.albedo_tex;
                TextureId b = (d.orm_override != kInvalidTexture) ? d.orm_override : sm.orm_tex;
                // The cut-out discards under 0.05 of texture alpha x tint alpha. With no texture of its own (the white one,
                // alpha 1) and a tint over that, an opaque draw can't lose a pixel to it: the shader with no discard.
                VkPipeline use = pipe;
                if (pipe == pipe_pbr_opaque_) {
                    const bool plain = tile_gpu(kTileNoDiscard) && (a == kInvalidTexture || a == tex_mgr_->default_white()) &&
                                       d.base_color.a * sm.base_color.a >= 0.05f;
                    if (plain) use = pipe_pbr_plain_;
                    else stats_.discard_draws++;
                }
                if (use == pipe_pbr_alpha_) stats_.blend_draws++;
                if (bound != use) {
                    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, use);
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_layout_, 0, 1, &fs.scene_set, 0, nullptr);
                    bound = use;
                }
                VkDescriptorSet mset = get_material_set(a, b);
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_layout_, 1, 1, &mset, 0, nullptr);

                PushData pc{};
                pc.model = d.model;
                pc.baseColor = d.base_color * sm.base_color;
                pc.pbrParams = { d.rough_scale * sm.roughness, d.rough_add,
                                 std::max(d.metallic, sm.metallic), static_cast<float>(d.mode) };
                pc.rimEmissive = glm::vec4(d.rim_color, d.rim_strength);
                pc.extra = { static_cast<float>(d.skin_offset), d.uv_scale, 0.0f, 0.0f };
                if (overdraw_mode_) pc.baseColor = od_weights(item_cat(d), od_pbr_, kOdPbr, use == pipe_pbr_alpha_, sm.index_count / 3, use == pipe_pbr_alpha_ ? "pbr, blended" : use == pipe_pbr_plain_ ? "pbr, plain" : "pbr, cut-out");
                vkCmdPushConstants(cmd, pipe_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
                vkCmdDrawIndexed(cmd, sm.index_count, 1, sm.first_index, sm.vertex_offset, 0);
                stats_.draw_calls++; stats_.pbr_draws++;
                stats_.triangles += sm.index_count / 3;
            }
        };

        // An instanced batch: one draw per primitive for all the items in it.
        auto draw_batch = [&](const LibInstBatch& b) {
            const DrawItem& d = *b.first;
            const Mesh* m = mesh_mgr_->get(d.mesh);
            if (!m) return;
            VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &m->vertex_buf.buffer, &off);
            vkCmdBindIndexBuffer(cmd, m->index_buf.buffer, 0, VK_INDEX_TYPE_UINT32);
            for (size_t si = 0; si < m->submeshes.size(); ++si) {
                const auto& sm = m->submeshes[si];
                if (sm.index_count == 0) continue;
                const int mat = slot_material(d, sm, si);
                VkDescriptorSet mset = get_library_set(mat);
                if (!mset) continue;
                const MaterialDef* md = mat_lib_->get(mat);
                const int kind = md ? lib_opaque_kind(*md, sm, opaque_mirror_[b.first_index] != 0) : kLibOpaque;
                VkPipeline p = md ? lib_pipe(*md, kind) : pipe_lib_opaque_;
                if (p != bound) { vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p); bound = p; }
                if (kind == kLibCull) stats_.culled_draws++;
                if (kind < 0) stats_.discard_draws++;
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, lib_pipe_layout_, 0, 1, &fs.scene_set, 0, nullptr);
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, lib_pipe_layout_, 1, 1, &mset, 0, nullptr);
                PushData pc{};
                pc.model = d.model;
                pc.baseColor = d.base_color;
                pc.pbrParams = { d.glow_scale, 0.0f, 0.0f, 0.0f };
                pc.rimEmissive = glm::vec4(d.rim_color, d.rim_strength);
                pc.extra = { -1.0f, d.uv_scale, 0.0f, static_cast<float>(b.base + 1) };
                if (overdraw_mode_ && md) pc.baseColor = od_weights(opaque_cat_[b.first_index], od_lib_cost(*md), static_cast<int>(md->family), false, sm.index_count / 3 * b.count, md->path.c_str());
                vkCmdPushConstants(cmd, lib_pipe_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
                vkCmdDrawIndexed(cmd, sm.index_count, b.count, sm.first_index, sm.vertex_offset, 0);
                stats_.draw_calls++; stats_.lib_draws++;
                stats_.triangles += sm.index_count / 3 * b.count;
            }
        };

        // The opaque list's blended primitives go into the far-to-near queue first, in the order the game submitted them,
        // so that pass sorts the same list whatever order the opaque ones are drawn in.
        if (mat_lib_) {
            for (size_t li = 0; li < opaque_draws_.size(); ++li) {
                const DrawItem& d = opaque_draws_[li];
                if (lib_batched_[li] || !d.use_mesh_materials) continue;
                const Mesh* m = mesh_mgr_->get(d.mesh);
                if (!m || m->index_count == 0) continue;
                for (size_t si = 0; si < m->submeshes.size(); ++si) {
                    const auto& sm = m->submeshes[si];
                    const MaterialDef* md = sm.index_count ? mat_lib_->get(slot_material(d, sm, si)) : nullptr;
                    if (md && lib_blended(d, *md)) queue_blended(d, m, sm);
                }
            }
        }
        // The opaque draws, near to far with the hall and the duel room last (plan_opaque_order), so the pixels the table,
        // the board and the pieces cover are rejected before they are shaded.
        // (The fill counter's floor draws them twice, the first time for depth alone: what a depth pre-pass would leave.)
        const int opaque_times = (overdraw_mode_ && overdraw_floor_) ? 2 : 1;
        for (int ot = 0; ot < opaque_times; ++ot) {
            od_silent = ot + 1 < opaque_times;
            lib_masked_queue_.clear();
            defer_masked = tile_gpu(kTileNoDiscard);
            for (const OpaqueUnit& u : opaque_order_) {
                if (u.batch) draw_batch(lib_batches_[u.index]);
                else draw_item(opaque_draws_[u.index], pipe_pbr_opaque_, kSkip);
            }
            // The masked primitives, once every opaque one is down (E1): the only library draws whose shader discards.
            defer_masked = false;
            for (const auto& q : lib_masked_queue_) {
                const Mesh* m = mesh_mgr_->get(q.item->mesh);
                if (!m) continue;
                VkDeviceSize off = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &m->vertex_buf.buffer, &off);
                vkCmdBindIndexBuffer(cmd, m->index_buf.buffer, 0, VK_INDEX_TYPE_UINT32);
                draw_lib_submesh(*q.item, m, *q.sm, slot_material(*q.item, *q.sm, static_cast<size_t>(q.sm - m->submeshes.data())), kSkip);
            }
        }
        for (const DrawItem& d : alpha_draws_) draw_item(d, pipe_pbr_alpha_, kQueue);

        // Blended library primitives, far to near.
        if (!lib_blend_queue_.empty()) {
            std::sort(lib_blend_queue_.begin(), lib_blend_queue_.end(), [](const LibBlendDraw& a, const LibBlendDraw& b) { return a.depth > b.depth; });
            for (const auto& q : lib_blend_queue_) {
                const Mesh* m = mesh_mgr_->get(q.item->mesh);
                if (!m) continue;
                VkDeviceSize off = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &m->vertex_buf.buffer, &off);
                vkCmdBindIndexBuffer(cmd, m->index_buf.buffer, 0, VK_INDEX_TYPE_UINT32);
                int mat = q.sm->material;
                const size_t si = static_cast<size_t>(q.sm - m->submeshes.data());
                if (q.item->material_overrides && si < q.item->material_overrides->size() && (*q.item->material_overrides)[si] >= 0) {
                    mat = (*q.item->material_overrides)[si];
                }
                draw_lib_submesh(*q.item, m, *q.sm, mat, kDraw);
            }
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_layout_, 0, 1, &fs.scene_set, 0, nullptr);
        }

        // FX & World-Space UI Quads
        for (const auto& fx : fx_draws_) {
            const Mesh* m = mesh_mgr_->get(fx.xz_plane ? mesh_mgr_->unit_xz_quad() : mesh_mgr_->unit_quad());
            if (!m) continue;
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fx.additive ? pipe_fx_additive_ : pipe_fx_alpha_);
            VkDescriptorSet mset = get_material_set(fx.main_tex, fx.aux_tex);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_layout_, 1, 1, &mset, 0, nullptr);
            VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &m->vertex_buf.buffer, &off);
            vkCmdBindIndexBuffer(cmd, m->index_buf.buffer, 0, VK_INDEX_TYPE_UINT32);

            PushData pc{};
            pc.model = fx.model;
            pc.baseColor = fx.color;
            pc.pbrParams = { fx.params.x, fx.params.y, fx.params.z, static_cast<float>(fx.mode) };
            pc.rimEmissive = fx.rim;
            pc.extra = { fx.clip_v, 0.0f, 0.0f, 0.0f };
            if (fx.mode == kFxUiQuad) {   // the part of its texture a UI quad shows (fx_quad.frag mode 0)
                pc.pbrParams.y = fx.uv_rect.z;
                pc.pbrParams.z = fx.uv_rect.w;
                pc.extra.y = fx.uv_rect.x;
                pc.extra.z = fx.uv_rect.y;
            }
            if (overdraw_mode_) pc.baseColor = od_weights(fx_cat_[static_cast<size_t>(&fx - fx_draws_.data())], od_fx_, kOdFx, true, 2, fx.additive ? "quad, additive" : fx.mode == kFxUiQuad ? "quad, page" : "quad");
            vkCmdPushConstants(cmd, pipe_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
            vkCmdDrawIndexed(cmd, m->index_count, 1, 0, 0, 0);
            stats_.draw_calls++; stats_.fx_draws++;
            stats_.triangles += m->index_count / 3;
        }

        // Translucent Articulated Ghost Hands (last so Fresnel glass glows over table/cards)
        if (!ghost_draws_.empty()) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_ghost_hand_);
            for (const auto& gh : ghost_draws_) {
                const Mesh* m = mesh_mgr_->get(gh.mesh);
                if (!m || m->index_count == 0) continue;
                VkDeviceSize off = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &m->vertex_buf.buffer, &off);
                vkCmdBindIndexBuffer(cmd, m->index_buf.buffer, 0, VK_INDEX_TYPE_UINT32);
                PushData pc{};
                pc.model = gh.model;
                pc.baseColor = gh.color;
                pc.pbrParams = glm::vec4(gh.wrist_pos, gh.fade_len);
                pc.rimEmissive = glm::vec4(gh.hand_dir, gh.pinch_glow);
                if (overdraw_mode_) pc.baseColor = od_weights(ghost_cat_[static_cast<size_t>(&gh - ghost_draws_.data())], od_hand_, kOdHand, true, m->index_count / 3, "hand");
                vkCmdPushConstants(cmd, pipe_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
                vkCmdDrawIndexed(cmd, m->index_count, 1, 0, 0, 0);
                stats_.draw_calls++; stats_.other_draws++;
                stats_.triangles += m->index_count / 3;
            }
        }

        vkCmdEndRenderPass(cmd);
    }

    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, fs.query_pool, 1);
    vkEndCommandBuffer(cmd);
    fs.has_queries = true;
}

bool Renderer::render_and_present_desktop(const std::string& screenshot_png_path) {
    auto& fs = frames_[frame_idx_];
    vkWaitForFences(ctx_->device(), 1, &fs.fence, VK_TRUE, UINT64_MAX);
    if (tex_mgr_) tex_mgr_->release_frame_staging(frame_idx_);   // this slot's last commands are done with their staging

    if (fs.has_queries) {
        uint64_t ts[2]{};
        if (vkGetQueryPoolResults(ctx_->device(), fs.query_pool, 0, 2, sizeof(ts), ts, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            if (ts[1] > ts[0]) {
                stats_.gpu_frame_ms = static_cast<float>((ts[1] - ts[0]) * ctx_->timestamp_period_ns() * 1e-6);
            }
        }
    }

    uint32_t img_idx = 0;
    VkResult ar = vkAcquireNextImageKHR(ctx_->device(), ctx_->swapchain(), UINT64_MAX, fs.img_avail, VK_NULL_HANDLE, &img_idx);
    if (ar == VK_ERROR_OUT_OF_DATE_KHR) return false;

    vkResetFences(ctx_->device(), 1, &fs.fence);
    vkResetCommandBuffer(fs.cmd, 0);

    const VkExtent2D ext = ctx_->swapchain_extent();
    VkFramebuffer fb = get_or_create_framebuffer(ctx_->swapchain_views()[img_idx], ext.width, ext.height);
    record_frame_commands(fs.cmd, fs, fb, ext.width, ext.height);

    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &fs.img_avail;
    si.pWaitDstStageMask = &wait_stage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &fs.cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &fs.render_done;
    vkQueueSubmit(ctx_->graphics_queue(), 1, &si, fs.fence);

    if (!screenshot_png_path.empty()) {
        vkWaitForFences(ctx_->device(), 1, &fs.fence, VK_TRUE, UINT64_MAX);
        save_image_to_png(ctx_->swapchain_images()[img_idx], ctx_->swapchain_format(),
                          ext.width, ext.height, screenshot_png_path);
    }

    VkSwapchainKHR sc = ctx_->swapchain();
    VkPresentInfoKHR pi{};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &fs.render_done;
    pi.swapchainCount = 1;
    pi.pSwapchains = &sc;
    pi.pImageIndices = &img_idx;
    vkQueuePresentKHR(ctx_->graphics_queue(), &pi);

    if (mesh_mgr_) mesh_mgr_->next_dynamic_frame();   // the hands' next update writes other buffers than this frame drew from
    frame_idx_ = (frame_idx_ + 1) % kMaxFramesInFlight;
    return true;
}

bool Renderer::render_to_external_target(VkImage /*color_image*/, VkImageView color_view,
                                         uint32_t width, uint32_t height, VkImageView fdm_view) {
    if (use_fdm_ && fdm_view == VK_NULL_HANDLE) return false;   // a density-map pass needs the image's map
    if (width != width_ || height != height_) {
        if (!resize(width, height)) return false;
    }
    auto& fs = frames_[frame_idx_];
    vkWaitForFences(ctx_->device(), 1, &fs.fence, VK_TRUE, UINT64_MAX);
    if (tex_mgr_) tex_mgr_->release_frame_staging(frame_idx_);   // this slot's last commands are done with their staging

    if (fs.has_queries) {
        uint64_t ts[2]{};
        if (vkGetQueryPoolResults(ctx_->device(), fs.query_pool, 0, 2, sizeof(ts), ts, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            if (ts[1] > ts[0]) {
                stats_.gpu_frame_ms = static_cast<float>((ts[1] - ts[0]) * ctx_->timestamp_period_ns() * 1e-6);
            }
        }
    }

    vkResetFences(ctx_->device(), 1, &fs.fence);
    vkResetCommandBuffer(fs.cmd, 0);

    VkFramebuffer fb = get_or_create_framebuffer(color_view, width, height, fdm_view);
    record_frame_commands(fs.cmd, fs, fb, width, height);

    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &fs.cmd;
    vkQueueSubmit(ctx_->graphics_queue(), 1, &si, fs.fence);

    if (mesh_mgr_) mesh_mgr_->next_dynamic_frame();   // the hands' next update writes other buffers than this frame drew from
    frame_idx_ = (frame_idx_ + 1) % kMaxFramesInFlight;
    return true;
}

bool Renderer::save_image_to_png(VkImage src_image, VkFormat fmt, uint32_t w, uint32_t h, const std::string& path) {
    return save_layer_png(src_image, 0, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, fmt, w, h, path);
}

bool Renderer::read_layer(VkImage src_image, uint32_t layer, VkImageLayout layout, uint32_t w, uint32_t h, uint32_t bytes_per_pixel,
                          std::vector<uint8_t>& out) {
    const VkDeviceSize sz = static_cast<VkDeviceSize>(w) * h * bytes_per_pixel;
    GpuBuffer readback;
    if (!ctx_->create_buffer(sz, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VMA_MEMORY_USAGE_AUTO_PREFER_HOST, true, readback)) {
        return false;
    }
    ctx_->immediate_submit([&](VkCommandBuffer cmd) {
        ctx_->transition_image_layout(cmd, src_image, VK_IMAGE_ASPECT_COLOR_BIT,
                                      layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0, 1, layer, 1);
        VkBufferImageCopy region{};
        region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, layer, 1 };
        region.imageExtent = { w, h, 1 };
        vkCmdCopyImageToBuffer(cmd, src_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &region);
        ctx_->transition_image_layout(cmd, src_image, VK_IMAGE_ASPECT_COLOR_BIT,
                                      VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, layout, 0, 1, layer, 1);
    });
    out.resize(static_cast<size_t>(sz));
    std::memcpy(out.data(), readback.mapped, static_cast<size_t>(sz));
    ctx_->destroy_buffer(readback);
    return true;
}

bool Renderer::save_layer_png(VkImage src_image, uint32_t layer, VkImageLayout layout, VkFormat fmt, uint32_t w, uint32_t h,
                              const std::string& path) {
    std::vector<uint8_t> rgba;
    if (!read_layer(src_image, layer, layout, w, h, 4, rgba)) return false;

    const bool is_bgra = (fmt == VK_FORMAT_B8G8R8A8_SRGB || fmt == VK_FORMAT_B8G8R8A8_UNORM);
    if (is_bgra) {
        for (size_t i = 0; i < rgba.size(); i += 4) {
            std::swap(rgba[i], rgba[i + 2]);
            rgba[i + 3] = 255;
        }
    }
    const int ok = stbi_write_png(path.c_str(), static_cast<int>(w), static_cast<int>(h), 4, rgba.data(), static_cast<int>(w * 4));
    if (ok) WARLOK_LOG_INFO("Captured screenshot: %s (%ux%u)", path.c_str(), w, h);
    return ok != 0;
}

} // namespace warlok::render
