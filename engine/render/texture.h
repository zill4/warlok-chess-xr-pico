#pragma once

#include "render/vk_context.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace warlok::render {

using TextureId = uint32_t;
constexpr TextureId kInvalidTexture = 0;

struct Texture {
    GpuImage image;
    VkSampler sampler = VK_NULL_HANDLE;
    bool is_dynamic = false;
};

// A texture file read and decoded with no GPU object yet: what load() has in hand just before its upload. Made on any
// thread (TextureManager::decode_file / decode_memory touch no manager state); the frame thread turns it into the same
// texture load() makes with commit_decoded (docs/XR_PORT_AUDIT.md E4, E8).
struct TextureData {
    bool ktx2 = false;                  // a KTX2 container as it is on disk: its levels go up as they are
    std::vector<uint8_t> file;          // ktx2: the whole file
    struct PixelFree { void operator()(uint8_t* p) const; };
    std::unique_ptr<uint8_t, PixelFree> pixels;   // otherwise RGBA8, width x height (the decoder's own buffer, not copied)
    uint32_t width = 0, height = 0;
    bool srgb = true;
    bool valid() const { return ktx2 ? !file.empty() : (pixels != nullptr && width > 0 && height > 0); }
    size_t byte_size() const { return ktx2 ? file.size() : static_cast<size_t>(width) * height * 4; }
};

class TextureManager {
public:
    bool init(const VkContext* ctx);
    void shutdown();

    // Load texture from cooked asset path (supports .ktx2 ASTC/RGBA8 and .png/.jpg via stb_image).
    // If rel_path ends in .png and a matching .ktx2 exists (and GPU supports ASTC), loads .ktx2!
    TextureId load(const std::string& rel_path, bool srgb = true);

    // Load from raw memory bytes (e.g. embedded glTF texture or PNG bytes).
    TextureId load_from_memory(const std::string& cache_key, const uint8_t* data, size_t size, bool srgb = true);

    // Upload decoded RGBA8 pixels (already in memory, e.g. a UI image the canvases decoded) as a mipmapped texture.
    TextureId upload_image(const uint8_t* rgba, uint32_t width, uint32_t height, bool srgb = true) {
        return upload_rgba8(rgba, width, height, srgb, true, false);
    }

    // The two halves of load(), for a load whose reading and decoding run on a worker thread. decode_file is load() up
    // to its upload (the ASTC .ktx2 beside a .png when astc_ok, else the file itself; PNG / JPG to RGBA8) and may run on
    // any thread; commit_decoded is the upload, on the frame thread, kept under the key load() looks up. The texture is
    // the one load() makes: both go through the same upload.
    static std::string file_key(const std::string& rel_path, bool srgb) { return rel_path + (srgb ? "#s" : "#l"); }
    static bool decode_file(const std::string& rel_path, bool srgb, bool astc_ok, TextureData& out);
    static bool decode_memory(const uint8_t* data, size_t size, bool srgb, TextureData& out);
    TextureId commit_decoded(const std::string& cache_key, TextureData&& d);
    TextureId find_cached(const std::string& cache_key) const;   // kInvalidTexture when not loaded
    bool astc_ok() const { return ctx_->supports_astc(); }

    // Create a dynamic RGBA8 texture (for retained UiCanvas panels & W1 card faces).
    TextureId create_dynamic_rgba8(uint32_t width, uint32_t height, bool srgb = true);
    // The same texture with its first pixels given (a card face painted off the frame thread): one upload, no zero fill.
    TextureId create_dynamic_rgba8_from(const uint8_t* rgba, uint32_t width, uint32_t height, bool srgb = true);
    // The new pixels go into a staging buffer and the call returns: nothing is submitted and nothing waits on the GPU.
    // The renderer records the copies at the head of its next frame's commands (flush_dynamic_updates), so a page
    // repaint or a card face no longer stalls the frame thread behind the frames in flight (docs/XR_PORT_AUDIT.md E7).
    bool update_dynamic_rgba8(TextureId id, const uint8_t* rgba, uint32_t width, uint32_t height);
    // A rectangle of a dynamic texture: its pixels, w x h, tightly packed. Queued and recorded as a whole update is, in the
    // order asked for; a page whose hovered button changed sends the button's rectangle, not its 6 MB (E5).
    bool update_dynamic_rgba8_rect(TextureId id, const uint8_t* rgba, uint32_t x, uint32_t y, uint32_t w, uint32_t h);
    void flush_dynamic_updates(VkCommandBuffer cmd, uint32_t frame_slot);
    void release_frame_staging(uint32_t frame_slot);   // that slot's commands have finished: its staging buffers are free

    // A new texture's or mesh's first upload (E7). Before the first frame is recorded (start-up), and inside an
    // ImmediateScope, `record` is submitted and waited for as it always was. Once frames are running it is kept and
    // recorded at the head of the next frame's own command buffer by flush_dynamic_updates, ahead of the dynamic
    // updates and of every draw, so nothing waits on the GPU behind the frames in flight; the staging buffers are freed
    // when that frame slot's fence has signalled. The commands are the same either way, and so is the result.
    void submit_upload(std::function<void(VkCommandBuffer)> record, std::initializer_list<GpuBuffer> staging, bool recycle = false);
    bool uploads_deferred() const { return defer_uploads_ && frames_started_ && immediate_depth_ == 0; }
    // Off: every upload is submitted and waited for, as before (the loader's off switch, for a before / after on one build).
    void set_defer_uploads(bool on) { defer_uploads_ = on; }
    bool frames_started() const { return frames_started_; }
    // Renderer::get_library_set runs while a frame's commands are being recorded, after the flush: a texture first
    // loaded there has to be complete for the draw it is bound to, so inside this scope uploads submit and wait.
    class ImmediateScope {
    public:
        explicit ImmediateScope(TextureManager* m) : m_(m) { if (m_) ++m_->immediate_depth_; }
        ~ImmediateScope() { if (m_) --m_->immediate_depth_; }
        ImmediateScope(const ImmediateScope&) = delete;
        ImmediateScope& operator=(const ImmediateScope&) = delete;
    private:
        TextureManager* m_;
    };

    // load() on a texture that is not in yet asks the hook first (the asset loader: it commits a finished request now,
    // waits for one being decoded, or drops a queued one and returns false). With late logging on, a file that load()
    // then has to read and decode on the calling thread is logged as "WARLOK_LOAD late: texture <path> <ms>".
    void set_miss_hook(std::function<bool(const std::string& cache_key)> hook) { miss_hook_ = std::move(hook); }
    void set_late_log(bool on) { late_log_ = on; }

    // HDR lat-long environment (.hdr, e.g. Unreal's exported sky cubemap TC_XRHall3D): RGBA16F with a box-filtered
    // mip chain, so a reflection can pick its blur by roughness. Also returns the irradiance as 9 SH coefficients
    // (RGB in xyz; band order 00, 1-1, 10, 11, 2-2, 2-1, 20, 21, 22), already convolved with the cosine lobe.
    TextureId load_hdr_equirect(const std::string& rel_path, glm::vec4 out_sh9[9], uint32_t* out_mips = nullptr);

    // Choose clamp instead of repeat addressing for a loaded texture (Unreal TA_CLAMP).
    void set_clamp(TextureId id, bool clamp);

    TextureId default_white() const { return white_id_; }
    TextureId default_normal() const { return normal_id_; }
    TextureId default_orm() const { return orm_id_; }
    TextureId default_black() const { return black_id_; }
    TextureId default_clear() const { return clear_id_; }   // 1 x 1, fully transparent: a UI quad drawn with it shows nothing

    const Texture* get(TextureId id) const;

private:
    TextureId upload_rgba8(const uint8_t* rgba, uint32_t width, uint32_t height, bool srgb, bool gen_mips, bool dynamic);
    TextureId upload_ktx2(const uint8_t* data, size_t size);

    const VkContext* ctx_ = nullptr;
    VkSampler sampler_linear_repeat_ = VK_NULL_HANDLE;
    VkSampler sampler_linear_clamp_ = VK_NULL_HANDLE;

    std::vector<Texture> textures_; // index 0 unused (kInvalidTexture)

    struct PendingUpdate { TextureId id = kInvalidTexture; GpuBuffer staging; uint32_t w = 0, h = 0, x = 0, y = 0; bool whole = true; };
    std::vector<PendingUpdate> pending_;            // waiting for the next frame's commands
    static constexpr uint32_t kStagingSlots = 4;
    std::vector<GpuBuffer> in_flight_[kStagingSlots];   // by the frame slot whose commands read them
    std::vector<GpuBuffer> free_staging_;           // kept for the next update of the same size
    GpuBuffer take_staging(VkDeviceSize size);      // one of free_staging_ of exactly this size, else a new buffer
    void keep_staging(GpuBuffer b);                 // back to free_staging_ while it has room, else destroyed
    static constexpr VkDeviceSize kKeptStagingBytes = 48ull << 20;   // a card face is 3 MB, a 2048 x 2048 RGBA8 level 16 MB

    struct DeferredUpload { std::function<void(VkCommandBuffer)> record; std::vector<GpuBuffer> staging; bool recycle = false; };
    std::vector<DeferredUpload> deferred_;          // first uploads waiting for the next frame's commands, in order
    std::vector<GpuBuffer> in_flight_once_[kStagingSlots];   // their staging, destroyed once that slot has finished
    bool frames_started_ = false;                   // a frame has been recorded: from here uploads are deferred
    bool defer_uploads_ = true;
    int immediate_depth_ = 0;
    std::function<bool(const std::string&)> miss_hook_;
    bool late_log_ = false;
    std::unordered_map<std::string, TextureId> cache_;

    TextureId white_id_ = kInvalidTexture;
    TextureId orm_id_ = kInvalidTexture;
    TextureId black_id_ = kInvalidTexture;
    TextureId clear_id_ = kInvalidTexture;
    TextureId normal_id_ = kInvalidTexture;
};

} // namespace warlok::render
