#pragma once

#include "render/material_library.h"
#include "render/mesh.h"
#include "render/texture.h"
#include "render/vk_context.h"

#include <glm/glm.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace warlok::render {

enum MaterialMode : int {
    kMatFigure    = 0,  // Rigged monster / statue: enforces FigureRoughMin=0.6, FigureMetalScale=0.25
    kMatPropPbr   = 1,  // Table, briefcase, chips, tiles, brass, leather, baize
    kMatHallBaked = 2,  // Unlit lightmapped Hall3D (Base * Tint * Lightmap * 2.0)
    kMatUnlit     = 3,  // Glowing buttons, stamps, rings, spell beams
};

enum FxQuadMode : int {
    kFxUiQuad       = 0, // Crisp UI panel or W1 card face
    kFxBoardFrame   = 1, // Pure ALU board highlight / owner / ready frame
    kFxDuelSmoke    = 2, // Dual-panning atmospheric smoke backdrop
    kFxDuelFloor    = 3, // Radial-fade marble floor
    kFxTerrainAnim  = 4, // Animated water / lava / void terrain
};

struct FrameCamera {
    uint32_t eye_count = 1; // 1 for desktop preview, 2 for stereo OpenXR multiview
    glm::mat4 view[2]{glm::mat4(1.0f), glm::mat4(1.0f)};
    glm::mat4 proj[2]{glm::mat4(1.0f), glm::mat4(1.0f)};
    glm::vec3 eye_pos[2]{glm::vec3(0.0f), glm::vec3(0.0f)};
    glm::vec4 clear_color{0.025f, 0.022f, 0.032f, 1.0f};
    float time_sec = 0.0f;
};

struct SceneLighting {
    glm::vec3 sun_dir{0.35f, 0.85f, 0.38f};
    float sun_intensity = 2.1f;
    glm::vec3 sun_color{1.0f, 0.94f, 0.84f};
    float ambient_scale = 1.0f;

    glm::vec3 spot_pos{0.0f, 1.85f, 0.0f};
    float spot_inv_sq = 0.45f;
    glm::vec3 spot_dir{0.0f, -1.0f, 0.0f};
    float spot_cos = 0.72f;
    glm::vec3 spot_color{1.0f, 0.88f, 0.70f};
    float spot_intensity = 2.6f;

    glm::vec3 sky_sh0{0.24f, 0.21f, 0.20f}; // Warm stone hall base ambient
    float env_reflect = 0.65f;
    glm::vec3 sky_sh1{0.10f, 0.09f, 0.08f}; // Up/down gradient
    glm::vec3 sky_sh2{0.06f, 0.04f, 0.02f}; // Side warmth

    glm::vec3 shadow_focus{0.0f, 0.78f, 0.0f}; // Table board center
    float shadow_half_extent = 0.45f;          // Tight around 40cm board + pieces
    float shadow_strength = 0.58f;
    float figure_rough_min = 0.60f;            // warlok.FigureRoughMin (never shiny!)
    float figure_metal_scale = 0.25f;          // warlok.FigureMetalScale

    // Unreal's set lighting for materials drawn from the MaterialLibrary (2026-12-04): the level's spotlight (the
    // chandelier's pool on the table), the sky light's cubemap as irradiance SH and a reflection map.
    glm::vec3 lamp_pos{0.0f, 1.89f, -1.79f};
    glm::vec3 lamp_dir{0.0f, -0.524f, 0.852f};
    glm::vec3 lamp_color{0.0f};                // linear colour x intensity at 1 m (engine units)
    float lamp_cos_inner = 0.97f;
    float lamp_cos_outer = 0.866f;
    float lamp_radius = 4.8f;
    float sky_intensity = 1.0f;
    glm::vec4 sky_sh9[9]{};                    // irradiance SH of the sky cubemap (TextureManager::load_hdr_equirect)
    TextureId env_tex = kInvalidTexture;       // lat-long HDR reflection map with mips
    float env_mips = 1.0f;
    glm::vec4 fake[4]{};                       // family-specific runtime inputs (the headset's fake light), see lib_scene.frag
    glm::mat4 ue_from_world{1.0f};             // engine world (m) -> Unreal world (uu): Unreal's world-space materials
};

struct DrawItem {
    MeshId mesh = kInvalidMesh;
    glm::mat4 model{1.0f};
    MaterialMode mode = kMatPropPbr;
    glm::vec4 base_color{1.0f};
    float rough_scale = 1.0f;
    float rough_add = 0.0f;
    float metallic = 0.0f;
    glm::vec3 rim_color{0.92f, 0.76f, 0.42f};
    float rim_strength = 0.0f;
    float uv_scale = 1.0f;
    TextureId albedo_override = kInvalidTexture;
    TextureId orm_override = kInvalidTexture;
    int32_t skin_offset = -1; // >=0 offset into Renderer's per-frame skin matrix buffer
    // Into the sun's shadow map. Only a piece casts, as in Unreal (warlok.XR.Shadows 1: ApplyRenderBudget sets CastShadow on
    // AChessPiece's primitives and clears it on every other actor's, WarlokXRPlayerController.cpp:779-808): the renderer
    // keeps this flag only on draws submitted under kCatFigures.
    bool cast_shadow = false;
    bool transparent = false;
    // Draw each primitive with its Unreal slot material (SubMesh::material) instead of the overrides above. base_color
    // still multiplies the material (fades, tints), rim_* still adds the selection glow.
    bool use_mesh_materials = false;
    float glow_scale = 0.0f; // > 0: multiplies an unlit glow material's strength (Unreal MIDs that pulse a Glow param)
    // Per-draw material replacement for every primitive (a level component's overrides), -1 = keep the slot's.
    const std::vector<int>* material_overrides = nullptr;
};

struct GhostHandDraw {
    MeshId mesh = kInvalidMesh;
    glm::mat4 model{1.0f};
    glm::vec4 color{0.68f, 0.86f, 1.0f, 0.58f};
    glm::vec3 wrist_pos{0.0f};
    glm::vec3 hand_dir{0.0f, 0.0f, -1.0f};
    float fade_len = 0.04f;
    float pinch_glow = 0.0f;
};

struct FxQuadDraw {
    glm::mat4 model{1.0f};
    TextureId main_tex = kInvalidTexture;
    TextureId aux_tex = kInvalidTexture;
    FxQuadMode mode = kFxUiQuad;
    glm::vec4 color{1.0f};
    glm::vec4 params{0.07f, 0.14f, 3.0f, 0.0f};
    glm::vec4 rim{0.0f};
    // A UI quad shown down to this far (0..1 from its top; 0 = all of it): a page typing in group by group without a repaint.
    float clip_v = 0.0f;
    // A UI quad's part of its texture (u, v, width, height in 0..1): a page's ticker scrolling inside its bar, a group of a page
    // typing in on its own. The whole texture unless set.
    glm::vec4 uv_rect{ 0.0f, 0.0f, 1.0f, 1.0f };
    bool additive = false;
    bool xz_plane = false;
};

struct RenderStats {
    uint32_t draw_calls = 0;
    uint32_t shadow_draws = 0, lib_draws = 0, pbr_draws = 0, fx_draws = 0, other_draws = 0;   // draw_calls by pass
    uint32_t triangles = 0;
    uint32_t skinned_joints = 0;
    float gpu_frame_ms = 0.0f;
    uint32_t culled_draws = 0;   // of lib_draws: through the back-face-culled pipeline
    uint32_t discard_draws = 0;  // opaque draws (depth written) whose shader can still discard: masked materials, textured PBR
    uint32_t blend_draws = 0;    // of lib_draws and pbr_draws: blended (fx_draws and other_draws are all blended too)
    uint32_t render_passes = 0;  // passes begun this frame: the main one, and the shadow pass when something casts
};

class Renderer {
public:
    ~Renderer() { if (fam_thread_.joinable()) fam_thread_.join(); }
    bool init(VkContext* ctx, TextureManager* tex_mgr, MeshManager* mesh_mgr,
              VkFormat color_format, uint32_t width, uint32_t height,
              uint32_t eye_count, VkSampleCountFlagBits msaa_samples);
    void shutdown();

    bool resize(uint32_t width, uint32_t height);

    // Begin collecting draw commands for a new frame.
    void begin_frame(const FrameCamera& cam, const SceneLighting& lighting);

    // Append skin matrices for one animated figure; returns skin_offset for DrawItem.
    int32_t push_skin_matrices(const glm::mat4* matrices, uint32_t count);

    void submit_mesh(const DrawItem& item);

    // Unreal materials for DrawItem::use_mesh_materials (set once after loading assets/materials.json).
    void set_material_library(const MaterialLibrary* lib);
    void submit_ghost_hand(const GhostHandDraw& item);
    void submit_fx_quad(const FxQuadDraw& item);

    // Desktop present path (acquires swapchain image, renders, optionally saves PNG, presents).
    bool render_and_present_desktop(const std::string& screenshot_png_path = {});

    // OpenXR stereo path (renders directly into acquired OpenXR swapchain VkImageView). fdm_view: the runtime's fragment
    // density map for that image (XR_FB_foveation_vulkan), when set_fragment_density_map(true) was called before init.
    bool render_to_external_target(VkImage color_image, VkImageView color_view,
                                   uint32_t width, uint32_t height, VkImageView fdm_view = VK_NULL_HANDLE);
    // Foveation (Unreal's PICO profile: xr.OpenXRFBFoveationLevel 3, dynamic): the main pass takes the runtime's density
    // map, so the periphery shades at lower density. Call before init.
    // subsampled: the eye images were made subsampled (XR_META_vulkan_swapchain_create_info with
    // VK_IMAGE_CREATE_SUBSAMPLED_BIT_EXT), the layout PICO recommends for Vulkan. The pass's own attachments (depth and the
    // transient MSAA colour) are then made subsampled too: a pass with a density map takes other attachments only under the
    // device feature fragmentDensityMapNonSubsampledImages (VUID-VkFramebufferCreateInfo-renderPass-02553). A subsampled
    // image may not be copied, blitted or resolved by command (VUID-vkCmdCopyImage-srcImage-07969, -vkCmdBlitImage-dstImage-
    // 02545, -vkCmdResolveImage-dstImage-02546) and reads right only through a subsampled immutable sampler; nothing here
    // does either: the eye images, the MSAA colour and the depth are attachments of this one pass and nothing else.
    void set_fragment_density_map(bool on, bool subsampled = false) { use_fdm_ = on; fdm_subsampled_ = on && subsampled; }
    bool fragment_density_map() const { return use_fdm_; }
    bool subsampled_targets() const { return fdm_subsampled_; }
    // Whether the pass's own attachments can be subsampled images on this device at this size, layer count and sample count
    // (what create_main_render_pass_and_targets makes, asked of vkGetPhysicalDeviceImageFormatProperties with the flag). The
    // XR session asks before it makes the swapchain subsampled. phys must offer VK_EXT_fragment_density_map.
    static bool subsampled_targets_supported(VkPhysicalDevice phys, VkFormat color_format, uint32_t width, uint32_t height,
                                             uint32_t layers, VkSampleCountFlagBits samples);

    // The perf probe (warlok.PerfProbe): what each part of the frame costs on the headset, measured by leaving it out.
    // Diagnostics only; nothing ships with any of it on.
    // Two things besides the probe go by these: kCatHall and kCatRoom draw after every other opaque draw (E3), and only a
    // draw under kCatFigures casts a shadow (E10, DrawItem::cast_shadow).
    enum DrawCategory : uint32_t { kCatOther = 0, kCatHall, kCatSet, kCatRoom, kCatBoard, kCatFigures, kCatProps, kCatCards,
                                   kCatPanels, kCatHands, kCatCase, kCatCount };
    void set_draw_category(uint32_t c) { draw_category_ = c; }
    void set_probe(uint32_t hide_mask, bool skip_shadow, uint32_t shader_flags) {
        probe_hide_mask_ = hide_mask; probe_skip_shadow_ = skip_shadow; probe_shader_flags_ = shader_flags;
    }

    // What lets the tile GPU reject hidden pixels (docs/XR_PORT_AUDIT.md E1, E2, E3, E10), as the bits of the cvar
    // warlok.R.TileGpu (31 = all, the default). A bit taken out draws that part the way it was drawn before, so the headset
    // can measure what each saves ("warlok.R.TileGpu 30" at the console) and a still can be compared with and without.
    // What each does to the picture: 8 nothing; 1 nothing but a seam where two parts lie in one plane (the later draw wins
    // a tie); 2 takes away the back faces that showed a pixel wide along a silhouette or an open rim, as Unreal's one-sided
    // materials do; 4 is the same shader compiled without its discard (rounding apart, the same pixels); 16 is the same
    // code a family at a time (rounding apart, the same pixels: 0.05 % of a still's pixels move, nearly all by 1 to 7 levels).
    // warlok.R.LogOrder N logs the opaque draw order of the Nth frame from now.
    enum TileGpuBit : int {
        kTileSortOpaque = 1,    // E3: opaques near to far, the hall and the duel room last
        kTileCullBack = 2,      // E2: a one-sided material's back faces culled (where the mesh's winding can be trusted)
        kTileNoDiscard = 4,     // E1: opaque draws through the shaders with no discard, masked ones after them (2 needs 4)
        kTilePieceShadows = 8,  // E10: only the pieces cast (Unreal's warlok.XR.Shadows 1); no shadow pass without a caster
        kTileFamilyShaders = 16,// a library material through its family's own shader module, not the shared one (below)
    };

    // One layer of a colour image the renderer drew into (render_to_external_target), as a PNG: the benchmark's stills at
    // the headset's eye size. layout is the one the image is in, and is left in. Never for a subsampled image
    // (VUID-vkCmdCopyImageToBuffer-srcImage-07969): the benchmark's target isn't one.
    bool save_layer_png(VkImage image, uint32_t layer, VkImageLayout layout, VkFormat fmt, uint32_t w, uint32_t h, const std::string& path);

    // The benchmark's fill counter (desktop_main --bench-overdraw; shaders/overdraw.frag). With it on (before init) every
    // main-pass pipeline keeps its depth test, depth write and culling, but its fragment shader only adds its draw's weights
    // into the target (ONE / ONE; give init a float colour format and 1x MSAA). What the target then holds a pixel is what a
    // GPU that tests depth before it shades would have shaded, in the engine's own draw order: x fragments, y modelled
    // instructions / 1000, z texture samples, w transcendental operations. set_overdraw_part(c) counts only the draws
    // submitted under that DrawCategory (the others still write depth); -1 counts all. The costs come from the shaders'
    // SPIR-V (one a library family; the PBR, quad and hand shaders). Diagnostics only.
    struct ShaderCost { float instr = 0.0f, tex = 0.0f, transc = 0.0f; };
    void set_overdraw_mode(bool on) { overdraw_mode_ = on; }
    void set_overdraw_part(int category) { overdraw_part_ = category; }
    // The floor: the opaque draws go down once for depth alone and then are counted, which is what a depth pre-pass (or a
    // perfect draw order) would leave to shade.
    void set_overdraw_floor(bool on) { overdraw_floor_ = on; }
    // Count one shader's fragments only: a library family's id, or one of these. -1 counts all.
    enum : int { kOdPbr = 100, kOdFx = 101, kOdHand = 102 };
    void set_overdraw_shader(int shader) { overdraw_shader_ = shader; }
    // Count blended draws only (1), opaque only (0), or one draw by its place in the frame's order; -1 for either is all.
    void set_overdraw_blend(int which) { overdraw_blend_ = which; }
    void set_overdraw_serial(int serial) { overdraw_serial_ = serial; }
    struct OdDraw { uint8_t cat; int shader; bool blended; uint32_t tris; std::string what; };
    const std::vector<OdDraw>& overdraw_draws() const { return od_draws_; }   // the last counted frame's draws, in order
    void set_overdraw_costs(const std::vector<ShaderCost>& lib_by_family, ShaderCost pbr, ShaderCost fx, ShaderCost hand) {
        od_lib_ = lib_by_family; od_pbr_ = pbr; od_fx_ = fx; od_hand_ = hand;
    }
    // One layer of a colour image the renderer drew into, as it is in memory (bytes_per_pixel of its format).
    bool read_layer(VkImage image, uint32_t layer, VkImageLayout layout, uint32_t w, uint32_t h, uint32_t bytes_per_pixel,
                    std::vector<uint8_t>& out);

    // kTileFamilyShaders: the library shader compiled once a material family (render/CMakeLists.txt, -DWARLOK_FAMILY=n),
    // each carrying its family's code alone, so a pixel runs no other family's tests and its registers are sized to its own
    // path. Their pipelines are made on a worker once the pass and the material library are both there (init,
    // set_material_library), for the kinds the library's materials draw with; until the worker is done, and for any
    // material it made none for (a runtime one of a new kind), the shared module draws: the same code, the same picture but
    // for the driver's rounding.
    // wait_family_pipelines() waits for the worker (the benchmark, before it measures) and logs what it made.
    void wait_family_pipelines();
    bool family_pipelines_ready() const { return fam_ready_.load(std::memory_order_acquire); }

    const RenderStats& stats() const { return stats_; }
    // The last whole frame's counts (stats() is mid-frame while the game submits: its draws are counted as they're recorded).
    const RenderStats& last_frame_stats() const { return last_stats_; }

private:
    static constexpr uint32_t kMaxFramesInFlight = 2;
    static constexpr uint32_t kMaxSkinMatrices = 8192;
    static constexpr uint32_t kShadowSize = 1024;
    static constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
    bool use_fdm_ = false;
    bool fdm_subsampled_ = false;   // the density-map pass's attachments are subsampled images (set_fragment_density_map)
    bool overdraw_mode_ = false;    // the fill counter (set_overdraw_mode)
    int overdraw_part_ = -1;
    bool overdraw_floor_ = false;
    int overdraw_shader_ = -1;
    int overdraw_blend_ = -1, overdraw_serial_ = -1;
    std::vector<OdDraw> od_draws_;
    std::vector<ShaderCost> od_lib_;
    ShaderCost od_pbr_, od_fx_, od_hand_;
    std::vector<uint8_t> alpha_cat_, fx_cat_, ghost_cat_;   // per alpha_draws_ / fx_draws_ / ghost_draws_ item: its DrawCategory
    uint32_t draw_category_ = 0, probe_hide_mask_ = 0, probe_shader_flags_ = 0;
    bool probe_skip_shadow_ = false;
    bool probe_hidden() const { return (probe_hide_mask_ >> draw_category_) & 1u; }

    struct FrameSync {
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        VkSemaphore img_avail = VK_NULL_HANDLE;
        VkSemaphore render_done = VK_NULL_HANDLE;
        VkQueryPool query_pool = VK_NULL_HANDLE;
        GpuBuffer scene_ubo;
        GpuBuffer skin_ssbo;
        VkDescriptorSet scene_set = VK_NULL_HANDLE;
        bool has_queries = false;
    };

    bool create_descriptors();
    bool create_shadow_resources();
    bool create_main_render_pass_and_targets();
    bool create_pipelines();
    VkPipeline make_pipeline(const uint32_t* vs_code, size_t vs_sz, const uint32_t* fs_code, size_t fs_sz, VkRenderPass rp,
                             VkSampleCountFlagBits samples, bool depth_write, bool blend, bool additive, bool depth_bias,
                             bool has_color_att, VkPipelineLayout layout, bool cull_back) const;
    void start_family_pipelines();
    void destroy_main_targets();

    VkFramebuffer get_or_create_framebuffer(VkImageView target_view, uint32_t w, uint32_t h, VkImageView fdm_view = VK_NULL_HANDLE);
    VkDescriptorSet get_material_set(TextureId albedo, TextureId orm);
    bool create_library_resources();
    VkDescriptorSet get_library_set(int material);
    void update_scene_env_bindings(TextureId env);
    void record_frame_commands(VkCommandBuffer cmd, FrameSync& fs, VkFramebuffer fb, uint32_t w, uint32_t h);
    bool save_image_to_png(VkImage src_image, VkFormat fmt, uint32_t w, uint32_t h, const std::string& path);

    VkContext* ctx_ = nullptr;
    TextureManager* tex_mgr_ = nullptr;
    MeshManager* mesh_mgr_ = nullptr;

    VkFormat color_format_ = VK_FORMAT_B8G8R8A8_SRGB;
    VkFormat depth_format_ = kDepthFormat;
    uint32_t width_ = 1280;
    uint32_t height_ = 720;
    uint32_t eye_count_ = 1;
    VkSampleCountFlagBits msaa_ = VK_SAMPLE_COUNT_1_BIT;

    // Descriptors & Layouts
    VkDescriptorPool desc_pool_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout scene_set_layout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout mat_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout pipe_layout_ = VK_NULL_HANDLE;
    std::unordered_map<uint64_t, VkDescriptorSet> mat_set_cache_;

    // Shadow pass
    GpuImage shadow_img_;
    VkSampler shadow_sampler_ = VK_NULL_HANDLE;
    VkRenderPass shadow_rp_ = VK_NULL_HANDLE;
    VkFramebuffer shadow_fb_ = VK_NULL_HANDLE;
    bool shadow_map_clear_ = false;   // the map holds a clear and nothing else (all lit): a frame with no caster skips the pass

    // Main pass
    VkRenderPass main_rp_ = VK_NULL_HANDLE;
    GpuImage msaa_color_img_;
    GpuImage depth_img_;
    std::unordered_map<VkImageView, VkFramebuffer> fb_cache_;

    // Pipelines
    VkPipeline pipe_shadow_ = VK_NULL_HANDLE;
    VkPipeline pipe_pbr_opaque_ = VK_NULL_HANDLE;   // opaque with the alpha cut-out (a textured draw)
    VkPipeline pipe_pbr_plain_ = VK_NULL_HANDLE;    // opaque, no discard: a draw whose alpha can't fall under the cut (E1)
    VkPipeline pipe_pbr_alpha_ = VK_NULL_HANDLE;
    VkPipeline pipe_ghost_hand_ = VK_NULL_HANDLE;
    VkPipeline pipe_fx_alpha_ = VK_NULL_HANDLE;
    VkPipeline pipe_fx_additive_ = VK_NULL_HANDLE;

    // Unreal materials (MaterialLibrary): set 1 = material UBO + 5 textures
    const MaterialLibrary* mat_lib_ = nullptr;
    VkDescriptorPool lib_pool_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout lib_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout lib_pipe_layout_ = VK_NULL_HANDLE;
    VkPipeline pipe_lib_opaque_ = VK_NULL_HANDLE;
    VkPipeline pipe_lib_opaque_cull_ = VK_NULL_HANDLE;   // the same, back faces culled: one-sided materials (E2)
    VkPipeline pipe_lib_masked_ = VK_NULL_HANDLE;        // the shader that discards: masked materials, drawn after the opaque (E1)
    VkPipeline pipe_lib_blend_ = VK_NULL_HANDLE;
    VkPipeline pipe_lib_additive_ = VK_NULL_HANDLE;
    // kTileFamilyShaders: [module][kind], module kLibFamilyModule[family] (renderer.cpp). Written by the worker before it
    // sets fam_ready_; read by the frame thread only after it sees it set.
    static constexpr int kLibModules = 23;
    enum LibKind : int { kLibOpaque = 0, kLibCull, kLibBlend, kLibAdditive, kLibKinds };
    VkPipeline pipe_lib_fam_[kLibModules][kLibKinds] = {};
    std::thread fam_thread_;
    std::atomic<bool> fam_ready_{false};
    int fam_made_ = 0;
    double fam_ms_ = 0.0;
    bool fam_logged_ = false;
    GpuBuffer lib_ubo_;
    uint32_t lib_ubo_stride_ = 512;
    std::vector<VkDescriptorSet> lib_sets_;
    TextureId scene_env_bound_ = kInvalidTexture;
    struct LibBlendDraw { const DrawItem* item; const SubMesh* sm; float depth; };
    std::vector<LibBlendDraw> lib_blend_queue_;
    std::vector<LibBlendDraw> lib_masked_queue_;   // masked primitives of the opaque list, drawn once the opaque ones are down
    // Instanced library draws (2026-12-04): opaque, unskinned items with the same mesh, materials and parameters (the board's
    // tiles, the chips, the highlight bars) drawn as one draw per primitive, their matrices in the skin buffer (extra.w - 1 its
    // first). The items a batch takes are skipped by the item loop.
    struct LibInstBatch { const DrawItem* first; int32_t base; uint32_t count; uint32_t first_index; float depth; };
    std::vector<LibInstBatch> lib_batches_;
    std::vector<uint8_t> lib_batched_;   // per opaque_draws_ item: 1 when a batch draws it
    void plan_lib_batches();
    // The opaque draws in the order they go to the GPU (E3): each one a batch or an item, near to far by the view depth
    // of its bounds' centre, the hall and the duel room (kCatHall, kCatRoom) after everything else, as Unreal's
    // warlok.XR.BackgroundLast draws them. Blended draws are not touched: they stay far to near (lib_blend_queue_).
    struct OpaqueUnit { float depth; uint32_t index; bool batch; bool background; };
    std::vector<OpaqueUnit> opaque_order_;
    std::vector<uint8_t> opaque_cat_;    // per opaque_draws_ item: the DrawCategory it was submitted under
    std::vector<float> opaque_depth_;    // per opaque_draws_ item: view depth of its bounds' centre
    std::vector<uint8_t> opaque_mirror_; // per opaque_draws_ item: 1 when its matrix mirrors (which turns the winding over)
    bool background_item(uint32_t i) const { return opaque_cat_[i] == kCatHall || opaque_cat_[i] == kCatRoom; }
    // Parts that meet in shared planes: drawn in the order submitted, sorted as one thing (plan_opaque_order).
    static bool assembly_category(uint32_t c) { return c == kCatCase || c == kCatSet || c == kCatBoard; }
    float view_depth(const glm::vec3& world) const;
    void plan_opaque_order();

    // Per-frame sync
    FrameSync frames_[kMaxFramesInFlight]{};
    uint32_t frame_idx_ = 0;

    // Per-frame queued draws
    FrameCamera cur_cam_{};
    SceneLighting cur_light_{};
    std::vector<glm::mat4> skin_palette_;
    std::vector<DrawItem> opaque_draws_;
    std::vector<DrawItem> alpha_draws_;
    std::vector<GhostHandDraw> ghost_draws_;
    std::vector<FxQuadDraw> fx_draws_;
    RenderStats stats_{};
    RenderStats last_stats_{};
};

} // namespace warlok::render
