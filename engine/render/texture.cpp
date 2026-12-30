#include "render/texture.h"
#include "render/asset_io.h"
#include "core/log.h"

#include "stb/stb_image.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace warlok::render {

void TextureData::PixelFree::operator()(uint8_t* p) const { stbi_image_free(p); }

namespace {

#pragma pack(push, 1)
struct Ktx2Header {
    uint8_t identifier[12];
    uint32_t vkFormat;
    uint32_t typeSize;
    uint32_t pixelWidth;
    uint32_t pixelHeight;
    uint32_t pixelDepth;
    uint32_t layerCount;
    uint32_t faceCount;
    uint32_t levelCount;
    uint32_t supercompressionScheme;
    uint32_t dfdByteOffset;
    uint32_t dfdByteLength;
    uint32_t kvdByteOffset;
    uint32_t kvdByteLength;
    uint64_t sgdByteOffset;
    uint64_t sgdByteLength;
};
struct Ktx2LevelIndex {
    uint64_t byteOffset;
    uint64_t byteLength;
    uint64_t uncompressedByteLength;
};
#pragma pack(pop)

bool is_astc_format(VkFormat fmt) {
    return fmt >= VK_FORMAT_ASTC_4x4_UNORM_BLOCK && fmt <= VK_FORMAT_ASTC_12x12_SRGB_BLOCK;
}

// A KTX2 container's layout, checked: what upload_ktx2 needs to make the image and copy its levels. No Vulkan, any thread.
struct Ktx2Info {
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    uint32_t width = 0, height = 0, mips = 1;
    std::vector<Ktx2LevelIndex> levels;
    VkDeviceSize total_bytes = 0;
};

bool parse_ktx2(const uint8_t* data, size_t size, Ktx2Info& out) {
    if (size < sizeof(Ktx2Header)) return false;
    Ktx2Header hdr{};
    std::memcpy(&hdr, data, sizeof(Ktx2Header));
    if (hdr.supercompressionScheme != 0 || hdr.pixelWidth == 0 || hdr.pixelHeight == 0) return false;
    out.fmt = static_cast<VkFormat>(hdr.vkFormat);
    out.width = hdr.pixelWidth;
    out.height = hdr.pixelHeight;
    out.mips = std::max(1u, hdr.levelCount);
    const size_t idx_end = sizeof(Ktx2Header) + static_cast<size_t>(out.mips) * sizeof(Ktx2LevelIndex);
    if (size < idx_end) return false;
    out.levels.resize(out.mips);
    std::memcpy(out.levels.data(), data + sizeof(Ktx2Header), out.mips * sizeof(Ktx2LevelIndex));
    out.total_bytes = 0;
    for (const auto& lv : out.levels) {
        if (lv.byteOffset + lv.byteLength > size) return false;
        out.total_bytes += lv.byteLength;
    }
    return true;
}

bool is_ktx2(const uint8_t* data, size_t size) {
    return size >= sizeof(Ktx2Header) && std::memcmp(data, "\xabKTX 20\xbb\r\n\x1a\n", 12) == 0;
}

float ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace

bool TextureManager::init(const VkContext* ctx) {
    ctx_ = ctx;
    textures_.clear();
    textures_.push_back({}); // slot 0 = kInvalidTexture

    VkSamplerCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.anisotropyEnable = VK_TRUE;
    sci.maxAnisotropy = 4.0f;
    sci.maxLod = 12.0f;
    if (vkCreateSampler(ctx_->device(), &sci, nullptr, &sampler_linear_repeat_) != VK_SUCCESS) {
        return false;
    }

    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.anisotropyEnable = VK_TRUE;
    sci.maxAnisotropy = 4.0f;
    if (vkCreateSampler(ctx_->device(), &sci, nullptr, &sampler_linear_clamp_) != VK_SUCCESS) {
        return false;
    }

    const uint8_t white[4] = { 255, 255, 255, 255 };
    const uint8_t orm[4] = { 255, 192, 0, 255 }; // AO=1, Rough=0.75, Metal=0
    const uint8_t black[4] = { 0, 0, 0, 255 };
    white_id_ = upload_rgba8(white, 1, 1, false, false, false);
    orm_id_ = upload_rgba8(orm, 1, 1, false, false, false);
    black_id_ = upload_rgba8(black, 1, 1, false, false, false);
    const uint8_t clear[4] = { 0, 0, 0, 0 };
    clear_id_ = upload_rgba8(clear, 1, 1, false, false, false);
    const uint8_t flat_normal[4] = { 128, 128, 255, 255 };
    normal_id_ = upload_rgba8(flat_normal, 1, 1, false, false, false);
    return white_id_ != kInvalidTexture && orm_id_ != kInvalidTexture;
}

void TextureManager::shutdown() {
    if (!ctx_ || !ctx_->device()) return;
    for (size_t i = 1; i < textures_.size(); ++i) {
        ctx_->destroy_image(textures_[i].image);
    }
    textures_.clear();
    cache_.clear();
    for (auto& p : pending_) ctx_->destroy_buffer(p.staging);
    pending_.clear();
    for (auto& held : in_flight_) { for (auto& b : held) ctx_->destroy_buffer(b); held.clear(); }
    for (auto& b : free_staging_) ctx_->destroy_buffer(b);
    free_staging_.clear();
    for (auto& d : deferred_) { for (auto& b : d.staging) ctx_->destroy_buffer(b); }
    deferred_.clear();
    for (auto& held : in_flight_once_) { for (auto& b : held) ctx_->destroy_buffer(b); held.clear(); }
    if (sampler_linear_repeat_) {
        vkDestroySampler(ctx_->device(), sampler_linear_repeat_, nullptr);
        sampler_linear_repeat_ = VK_NULL_HANDLE;
    }
    if (sampler_linear_clamp_) {
        vkDestroySampler(ctx_->device(), sampler_linear_clamp_, nullptr);
        sampler_linear_clamp_ = VK_NULL_HANDLE;
    }
}

const Texture* TextureManager::get(TextureId id) const {
    if (id == kInvalidTexture || id >= textures_.size()) return &textures_[white_id_];
    return &textures_[id];
}

TextureId TextureManager::find_cached(const std::string& cache_key) const {
    auto it = cache_.find(cache_key);
    return it != cache_.end() ? it->second : kInvalidTexture;
}

// load() up to its upload. Any thread: it reads the asset and decodes it, and touches nothing of the manager's.
bool TextureManager::decode_file(const std::string& rel_path, bool srgb, bool astc_ok, TextureData& out) {
    out = TextureData{};
    out.srgb = srgb;
    std::vector<uint8_t> bytes;
    // Prefer hardware ASTC .ktx2 variant if GPU supports ASTC and cooked .ktx2 exists
    if (astc_ok && rel_path.size() > 4 && rel_path.substr(rel_path.size() - 4) == ".png") {
        std::string ktx_path = rel_path.substr(0, rel_path.size() - 4) + ".ktx2";
        if (warlok::io::read_asset(ktx_path, bytes)) {
            Ktx2Info info;
            if (parse_ktx2(bytes.data(), bytes.size(), info)) {   // astc_ok already holds, whatever its format
                out.ktx2 = true;
                out.file = std::move(bytes);
                out.width = info.width;
                out.height = info.height;
                return true;
            }
        }
    }

    if (!warlok::io::read_asset(rel_path, bytes) || bytes.empty()) return false;

    if (is_ktx2(bytes.data(), bytes.size())) {
        Ktx2Info info;
        if (!parse_ktx2(bytes.data(), bytes.size(), info)) return false;
        if (is_astc_format(info.fmt) && !astc_ok) return false;
        out.ktx2 = true;
        out.file = std::move(bytes);
        out.width = info.width;
        out.height = info.height;
        return true;
    }
    return decode_memory(bytes.data(), bytes.size(), srgb, out);
}

bool TextureManager::decode_memory(const uint8_t* data, size_t size, bool srgb, TextureData& out) {
    out = TextureData{};
    out.srgb = srgb;
    int w = 0, h = 0, comp = 0;
    stbi_uc* pixels = stbi_load_from_memory(data, static_cast<int>(size), &w, &h, &comp, 4);
    if (!pixels || w <= 0 || h <= 0) {
        if (pixels) stbi_image_free(pixels);
        return false;
    }
    out.pixels.reset(pixels);
    out.width = static_cast<uint32_t>(w);
    out.height = static_cast<uint32_t>(h);
    return true;
}

// The upload half of load(): frame thread.
TextureId TextureManager::commit_decoded(const std::string& cache_key, TextureData&& d) {
    if (!cache_key.empty()) {
        auto it = cache_.find(cache_key);
        if (it != cache_.end()) return it->second;
    }
    if (!d.valid()) return kInvalidTexture;
    TextureId id = d.ktx2 ? upload_ktx2(d.file.data(), d.file.size())
                          : upload_rgba8(d.pixels.get(), d.width, d.height, d.srgb, true, false);
    if (!cache_key.empty() && id != kInvalidTexture) cache_[cache_key] = id;
    return id;
}

TextureId TextureManager::load(const std::string& rel_path, bool srgb) {
    const std::string key = file_key(rel_path, srgb);
    auto it = cache_.find(key);
    if (it != cache_.end()) return it->second;
    // Asked for on the loader's worker and not in yet: it commits the finished request now or waits for the one being
    // decoded (true), or takes a queued one back so the blocking load below does it (false).
    if (miss_hook_ && miss_hook_(key)) {
        it = cache_.find(key);
        if (it != cache_.end()) return it->second;
    }

    const auto t0 = std::chrono::steady_clock::now();
    const bool astc = ctx_->supports_astc();
    TextureData d;
    if (!decode_file(rel_path, srgb, astc, d)) return kInvalidTexture;
    const bool was_sibling_ktx2 = d.ktx2 && astc && rel_path.size() > 4 && rel_path.substr(rel_path.size() - 4) == ".png";
    TextureId id = commit_decoded(key, std::move(d));
    if (id == kInvalidTexture && was_sibling_ktx2) {
        // The .ktx2 beside the .png would not go up: the .png itself, as before.
        TextureData png;
        if (decode_file(rel_path, srgb, false, png)) id = commit_decoded(key, std::move(png));
    }
    if (late_log_ && id != kInvalidTexture) WARLOK_LOG_LATE_LOAD("texture %s %.1f ms", rel_path.c_str(), ms_since(t0));
    return id;
}

TextureId TextureManager::load_from_memory(const std::string& cache_key, const uint8_t* data, size_t size, bool srgb) {
    if (!cache_key.empty()) {
        auto it = cache_.find(cache_key);
        if (it != cache_.end()) return it->second;
    }
    TextureData d;
    if (!decode_memory(data, size, srgb, d)) return kInvalidTexture;
    return commit_decoded(cache_key, std::move(d));
}

TextureId TextureManager::create_dynamic_rgba8(uint32_t width, uint32_t height, bool srgb) {
    std::vector<uint8_t> zeros(static_cast<size_t>(width) * height * 4, 0);
    return upload_rgba8(zeros.data(), width, height, srgb, false, true);
}

TextureId TextureManager::create_dynamic_rgba8_from(const uint8_t* rgba, uint32_t width, uint32_t height, bool srgb) {
    if (!rgba) return kInvalidTexture;
    return upload_rgba8(rgba, width, height, srgb, false, true);
}

GpuBuffer TextureManager::take_staging(VkDeviceSize size) {
    GpuBuffer b;
    for (size_t i = 0; i < free_staging_.size(); ++i) {
        if (free_staging_[i].size == size) {
            b = free_staging_[i];
            free_staging_.erase(free_staging_.begin() + static_cast<long>(i));
            return b;
        }
    }
    if (!ctx_->create_buffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_MEMORY_USAGE_AUTO_PREFER_HOST, true, b)) return GpuBuffer{};
    b.size = size;
    return b;
}

void TextureManager::submit_upload(std::function<void(VkCommandBuffer)> record, std::initializer_list<GpuBuffer> staging, bool recycle) {
    if (uploads_deferred()) {
        DeferredUpload d;
        d.record = std::move(record);
        d.staging.assign(staging.begin(), staging.end());
        d.recycle = recycle;
        deferred_.push_back(std::move(d));
        return;
    }
    ctx_->immediate_submit(record);
    for (GpuBuffer b : staging) {
        if (recycle) keep_staging(b);
        else ctx_->destroy_buffer(b);
    }
}

// Staging buffers are kept by size for the next upload of that size (pages, card faces and the textures of one cook are
// a handful of sizes): making a new host-visible buffer of several MB costs the frame thread more than the copy into it.
void TextureManager::keep_staging(GpuBuffer b) {
    VkDeviceSize kept = b.size;
    for (const auto& f : free_staging_) kept += f.size;
    if (free_staging_.size() < 12 && kept <= kKeptStagingBytes) free_staging_.push_back(b);
    else ctx_->destroy_buffer(b);
}

bool TextureManager::update_dynamic_rgba8(TextureId id, const uint8_t* rgba, uint32_t width, uint32_t height) {
    if (id == kInvalidTexture || id >= textures_.size() || !rgba) return false;
    Texture& tex = textures_[id];
    if (tex.image.width != width || tex.image.height != height) return false;

    const VkDeviceSize sz = static_cast<VkDeviceSize>(width) * height * 4;
    // A second update before the frame is recorded replaces the first: one copy a texture a frame. Rectangles queued for
    // it before this are under the whole image: dropped.
    for (size_t i = 0; i < pending_.size();) {
        if (pending_[i].id == id && !pending_[i].whole) { keep_staging(pending_[i].staging); pending_.erase(pending_.begin() + static_cast<long>(i)); }
        else ++i;
    }
    for (auto& p : pending_) {
        if (p.id == id) { std::memcpy(p.staging.mapped, rgba, static_cast<size_t>(sz)); return true; }
    }
    PendingUpdate up;
    up.id = id; up.w = width; up.h = height;
    up.staging = take_staging(sz);
    if (!up.staging.buffer) return false;
    std::memcpy(up.staging.mapped, rgba, static_cast<size_t>(sz));
    pending_.push_back(up);
    return true;
}

bool TextureManager::update_dynamic_rgba8_rect(TextureId id, const uint8_t* rgba, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    if (id == kInvalidTexture || id >= textures_.size() || !rgba || w == 0 || h == 0) return false;
    const Texture& tex = textures_[id];
    if (x + w > tex.image.width || y + h > tex.image.height) return false;
    if (x == 0 && y == 0 && w == tex.image.width && h == tex.image.height) return update_dynamic_rgba8(id, rgba, w, h);
    const VkDeviceSize sz = static_cast<VkDeviceSize>(w) * h * 4;
    // The same rectangle asked for again before the frame is recorded: the newer pixels take its place.
    if (!pending_.empty()) {
        PendingUpdate& last = pending_.back();
        if (last.id == id && !last.whole && last.x == x && last.y == y && last.w == w && last.h == h) {
            std::memcpy(last.staging.mapped, rgba, static_cast<size_t>(sz));
            return true;
        }
    }
    // Rectangles come in every size: their staging is taken by size class (a power of two from 64 KB), so the kept
    // buffers are found again.
    VkDeviceSize cls = 64u << 10;
    while (cls < sz) cls <<= 1;
    PendingUpdate up;
    up.id = id; up.w = w; up.h = h; up.x = x; up.y = y; up.whole = false;
    up.staging = take_staging(cls);
    if (!up.staging.buffer) return false;
    std::memcpy(up.staging.mapped, rgba, static_cast<size_t>(sz));
    pending_.push_back(up);
    return true;
}

// Called by the renderer right after it begins a frame's command buffer, outside any render pass.
void TextureManager::flush_dynamic_updates(VkCommandBuffer cmd, uint32_t frame_slot) {
    frames_started_ = true;   // from here a new texture's or mesh's first upload is recorded here too (submit_upload)
    auto& held = in_flight_[frame_slot % kStagingSlots];
    if (!deferred_.empty()) {
        // First uploads before the updates: an update may be for a texture made this same frame.
        auto& once = in_flight_once_[frame_slot % kStagingSlots];
        for (auto& d : deferred_) {
            d.record(cmd);
            for (auto& b : d.staging) (d.recycle ? held : once).push_back(b);
        }
        deferred_.clear();
    }
    if (pending_.empty()) return;
    for (auto& p : pending_) {
        if (p.id == kInvalidTexture || p.id >= textures_.size()) { free_staging_.push_back(p.staging); continue; }
        Texture& tex = textures_[p.id];
        ctx_->transition_image_layout(cmd, tex.image.image, VK_IMAGE_ASPECT_COLOR_BIT,
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 1);
        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.mipLevel = 0;
        region.imageSubresource.layerCount = 1;
        region.imageOffset = { static_cast<int32_t>(p.x), static_cast<int32_t>(p.y), 0 };
        region.imageExtent = { p.w, p.h, 1 };
        vkCmdCopyBufferToImage(cmd, p.staging.buffer, tex.image.image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        ctx_->transition_image_layout(cmd, tex.image.image, VK_IMAGE_ASPECT_COLOR_BIT,
                                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, 1);
        held.push_back(p.staging);   // read by this slot's commands: free once that slot's fence has signalled
    }
    pending_.clear();
}

// The renderer has waited on this slot's fence: the copies it recorded last time are done.
void TextureManager::release_frame_staging(uint32_t frame_slot) {
    auto& held = in_flight_[frame_slot % kStagingSlots];
    for (auto& b : held) keep_staging(b);
    held.clear();
    auto& once = in_flight_once_[frame_slot % kStagingSlots];
    for (auto& b : once) ctx_->destroy_buffer(b);
    once.clear();
}

TextureId TextureManager::upload_rgba8(const uint8_t* rgba, uint32_t width, uint32_t height,
                                       bool srgb, bool gen_mips, bool dynamic) {
    const uint32_t mips = (gen_mips && !dynamic && width > 1 && height > 1)
                              ? static_cast<uint32_t>(std::floor(std::log2(std::max(width, height)))) + 1
                              : 1;
    const VkFormat fmt = srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                    (mips > 1 ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);

    Texture tex;
    tex.is_dynamic = dynamic;
    tex.sampler = dynamic ? sampler_linear_clamp_ : sampler_linear_repeat_;
    if (!ctx_->create_image(width, height, mips, 1, VK_SAMPLE_COUNT_1_BIT, fmt, usage,
                            VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, tex.image)) {
        return kInvalidTexture;
    }

    const VkDeviceSize sz = static_cast<VkDeviceSize>(width) * height * 4;
    // Taken from, and returned to, the kept staging buffers (keep_staging).
    GpuBuffer staging = take_staging(sz);
    if (!staging.buffer) {
        ctx_->destroy_image(tex.image);
        return kInvalidTexture;
    }
    std::memcpy(staging.mapped, rgba, static_cast<size_t>(sz));

    // The copy and the mip chain (each level blitted from the one above, linear): the same commands whether they are
    // submitted now or recorded into the next frame (submit_upload).
    const VkContext* ctx = ctx_;
    const VkImage image = tex.image.image;
    const VkBuffer src = staging.buffer;
    submit_upload([ctx, image, src, width, height, mips](VkCommandBuffer cmd) {
        ctx->transition_image_layout(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT,
                                     VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, mips);
        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.mipLevel = 0;
        region.imageSubresource.layerCount = 1;
        region.imageExtent = { width, height, 1 };
        vkCmdCopyBufferToImage(cmd, src, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

        int32_t mw = static_cast<int32_t>(width);
        int32_t mh = static_cast<int32_t>(height);
        for (uint32_t i = 1; i < mips; ++i) {
            ctx->transition_image_layout(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT,
                                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, i - 1, 1);
            VkImageBlit blit{};
            blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 0, 1 };
            blit.srcOffsets[1] = { mw, mh, 1 };
            const int32_t nw = std::max(1, mw / 2);
            const int32_t nh = std::max(1, mh / 2);
            blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1 };
            blit.dstOffsets[1] = { nw, nh, 1 };
            vkCmdBlitImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
            ctx->transition_image_layout(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT,
                                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, i - 1, 1);
            mw = nw;
            mh = nh;
        }
        ctx->transition_image_layout(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT,
                                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, mips - 1, 1);
    }, { staging }, true);

    TextureId id = static_cast<TextureId>(textures_.size());
    textures_.push_back(tex);
    return id;
}

TextureId TextureManager::upload_ktx2(const uint8_t* data, size_t size) {
    Ktx2Info info;
    if (!parse_ktx2(data, size, info)) return kInvalidTexture;

    const VkFormat fmt = info.fmt;
    if (is_astc_format(fmt) && !ctx_->supports_astc()) return kInvalidTexture;

    const uint32_t mips = info.mips;
    const std::vector<Ktx2LevelIndex>& levels = info.levels;
    const VkDeviceSize total_bytes = info.total_bytes;

    Texture tex;
    tex.sampler = sampler_linear_repeat_;
    if (!ctx_->create_image(info.width, info.height, mips, 1, VK_SAMPLE_COUNT_1_BIT, fmt,
                            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                            VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, tex.image)) {
        return kInvalidTexture;
    }

    GpuBuffer staging = take_staging(total_bytes);
    if (!staging.buffer) {
        ctx_->destroy_image(tex.image);
        return kInvalidTexture;
    }

    std::vector<VkBufferImageCopy> copies;
    copies.reserve(mips);
    VkDeviceSize cursor = 0;
    uint32_t mw = info.width, mh = info.height;
    for (uint32_t i = 0; i < mips; ++i) {
        std::memcpy(static_cast<uint8_t*>(staging.mapped) + cursor, data + levels[i].byteOffset, levels[i].byteLength);
        VkBufferImageCopy c{};
        c.bufferOffset = cursor;
        c.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1 };
        c.imageExtent = { mw, mh, 1 };
        copies.push_back(c);
        cursor += levels[i].byteLength;
        mw = std::max(1u, mw / 2);
        mh = std::max(1u, mh / 2);
    }

    const VkContext* ctx = ctx_;
    const VkImage image = tex.image.image;
    const VkBuffer src = staging.buffer;
    submit_upload([ctx, image, src, mips, copies = std::move(copies)](VkCommandBuffer cmd) {
        ctx->transition_image_layout(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT,
                                     VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, mips);
        vkCmdCopyBufferToImage(cmd, src, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               static_cast<uint32_t>(copies.size()), copies.data());
        ctx->transition_image_layout(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT,
                                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, mips);
    }, { staging }, true);

    TextureId id = static_cast<TextureId>(textures_.size());
    textures_.push_back(tex);
    return id;
}

} // namespace warlok::render

// ------------------------------------------------------------------------------------------------------------------
// HDR lat-long environment (2026-12-04): Unreal's sky light cubemap, exported as a 2:1 Radiance .hdr.

namespace warlok::render {

namespace {

uint16_t float_to_half(float f) {
    uint32_t x;
    std::memcpy(&x, &f, 4);
    const uint32_t sign = (x >> 16) & 0x8000u;
    int32_t exp = static_cast<int32_t>((x >> 23) & 0xFF) - 127 + 15;
    uint32_t mant = x & 0x7FFFFFu;
    if (exp <= 0) return static_cast<uint16_t>(sign);                // flush tiny values to 0
    if (exp >= 31) return static_cast<uint16_t>(sign | 0x7BFFu);     // clamp to the largest half
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10) | (mant >> 13));
}

// Direction for lat-long texel (u, v) in engine axes. Unreal's cube import of a long-lat image maps an Unreal world
// direction W to u = 0.5 + atan2(W.x, -W.y) / 2pi, v = acos(W.z) / pi (TextureCompressorModule.cpp:2166-2200, via the
// port spec), and the engine maps Unreal (x, y, z) to (-x, z, -y). EnvDirToUV in lib_scene.frag is the inverse.
glm::vec3 latlong_dir(float u, float v) {
    const float a = (u - 0.5f) * 2.0f * 3.14159265f;
    const float theta = v * 3.14159265f;
    const float st = std::sin(theta);
    const glm::vec3 ue(std::sin(a) * st, -std::cos(a) * st, std::cos(theta));
    return glm::vec3(-ue.x, ue.z, -ue.y);
}

} // namespace

TextureId TextureManager::load_hdr_equirect(const std::string& rel_path, glm::vec4 out_sh9[9], uint32_t* out_mips) {
    for (int i = 0; i < 9; ++i) out_sh9[i] = glm::vec4(0.0f);
    std::vector<uint8_t> bytes;
    if (!warlok::io::read_asset(rel_path, bytes) || bytes.empty()) return kInvalidTexture;
    int w = 0, h = 0, n = 0;
    float* px = stbi_loadf_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &n, 3);
    if (!px || w < 2 || h < 2) {
        if (px) stbi_image_free(px);
        return kInvalidTexture;
    }

    // Irradiance SH9 (Ramamoorthi & Hanrahan): project radiance, then convolve with the clamped cosine.
    double acc[9][3] = {};
    double wsum = 0.0;
    for (int y = 0; y < h; ++y) {
        const float v = (y + 0.5f) / h;
        const float solid = std::sin(v * 3.14159265f); // texel area on the sphere (up to a constant)
        for (int x = 0; x < w; ++x) {
            const float u = (x + 0.5f) / w;
            const glm::vec3 d = latlong_dir(u, v);
            const float* c = px + (static_cast<size_t>(y) * w + x) * 3;
            const float basis[9] = {
                0.282095f,
                0.488603f * d.y, 0.488603f * d.z, 0.488603f * d.x,
                1.092548f * d.x * d.y, 1.092548f * d.y * d.z, 0.315392f * (3.0f * d.z * d.z - 1.0f),
                1.092548f * d.x * d.z, 0.546274f * (d.x * d.x - d.y * d.y)};
            for (int k = 0; k < 9; ++k) {
                acc[k][0] += c[0] * basis[k] * solid;
                acc[k][1] += c[1] * basis[k] * solid;
                acc[k][2] += c[2] * basis[k] * solid;
            }
            wsum += solid;
        }
    }
    const double norm = 4.0 * 3.14159265358979 / wsum;
    const float band[9] = {3.14159265f, 2.094395f, 2.094395f, 2.094395f, 0.785398f, 0.785398f, 0.785398f, 0.785398f, 0.785398f};
    // Stored with each basis function's constant folded in, so E(n)/pi = c0 + c1 n.y + c2 n.z + c3 n.x + c4 n.x n.y
    // + c5 n.y n.z + c6 (3 n.z^2 - 1) + c7 n.x n.z + c8 (n.x^2 - n.y^2): what lib_scene.frag SkySH evaluates.
    const float ycon[9] = {0.282095f, 0.488603f, 0.488603f, 0.488603f, 1.092548f, 1.092548f, 0.315392f, 1.092548f, 0.546274f};
    for (int k = 0; k < 9; ++k) {
        const float f = band[k] / 3.14159265f * ycon[k];
        out_sh9[k] = glm::vec4(static_cast<float>(acc[k][0] * norm) * f, static_cast<float>(acc[k][1] * norm) * f,
                               static_cast<float>(acc[k][2] * norm) * f, 0.0f);
    }

    // Box-filtered mip chain in RGBA16F.
    std::vector<std::vector<uint16_t>> levels;
    std::vector<float> cur(px, px + static_cast<size_t>(w) * h * 3);
    stbi_image_free(px);
    uint32_t lw = static_cast<uint32_t>(w), lh = static_cast<uint32_t>(h);
    while (true) {
        std::vector<uint16_t> lvl(static_cast<size_t>(lw) * lh * 4);
        for (size_t i = 0; i < static_cast<size_t>(lw) * lh; ++i) {
            lvl[i * 4 + 0] = float_to_half(cur[i * 3 + 0]);
            lvl[i * 4 + 1] = float_to_half(cur[i * 3 + 1]);
            lvl[i * 4 + 2] = float_to_half(cur[i * 3 + 2]);
            lvl[i * 4 + 3] = float_to_half(1.0f);
        }
        levels.push_back(std::move(lvl));
        if (lw == 1 && lh == 1) break;
        const uint32_t nw = std::max(1u, lw / 2), nh = std::max(1u, lh / 2);
        std::vector<float> next(static_cast<size_t>(nw) * nh * 3, 0.0f);
        for (uint32_t y = 0; y < nh; ++y) {
            for (uint32_t x = 0; x < nw; ++x) {
                for (int c = 0; c < 3; ++c) {
                    float s = 0.0f;
                    int cnt = 0;
                    for (uint32_t dy = 0; dy < 2; ++dy) {
                        for (uint32_t dx = 0; dx < 2; ++dx) {
                            const uint32_t sx = std::min(lw - 1, x * 2 + dx), sy = std::min(lh - 1, y * 2 + dy);
                            s += cur[(static_cast<size_t>(sy) * lw + sx) * 3 + c];
                            ++cnt;
                        }
                    }
                    next[(static_cast<size_t>(y) * nw + x) * 3 + c] = s / cnt;
                }
            }
        }
        cur.swap(next);
        lw = nw;
        lh = nh;
    }

    const uint32_t mips = static_cast<uint32_t>(levels.size());
    Texture tex;
    tex.sampler = sampler_linear_repeat_;
    if (!ctx_->create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), mips, 1, VK_SAMPLE_COUNT_1_BIT,
                            VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                            VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_2D, tex.image)) {
        return kInvalidTexture;
    }
    VkDeviceSize total = 0;
    for (const auto& l : levels) total += l.size() * sizeof(uint16_t);
    GpuBuffer staging;
    if (!ctx_->create_buffer(total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_MEMORY_USAGE_AUTO_PREFER_HOST, true, staging)) {
        ctx_->destroy_image(tex.image);
        return kInvalidTexture;
    }
    std::vector<VkBufferImageCopy> regions;
    VkDeviceSize off = 0;
    uint32_t mw = static_cast<uint32_t>(w), mh = static_cast<uint32_t>(h);
    for (uint32_t m = 0; m < mips; ++m) {
        std::memcpy(static_cast<uint8_t*>(staging.mapped) + off, levels[m].data(), levels[m].size() * sizeof(uint16_t));
        VkBufferImageCopy r{};
        r.bufferOffset = off;
        r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        r.imageSubresource.mipLevel = m;
        r.imageSubresource.layerCount = 1;
        r.imageExtent = { mw, mh, 1 };
        regions.push_back(r);
        off += levels[m].size() * sizeof(uint16_t);
        mw = std::max(1u, mw / 2);
        mh = std::max(1u, mh / 2);
    }
    ctx_->immediate_submit([&](VkCommandBuffer cmd) {
        ctx_->transition_image_layout(cmd, tex.image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, mips);
        vkCmdCopyBufferToImage(cmd, staging.buffer, tex.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               static_cast<uint32_t>(regions.size()), regions.data());
        ctx_->transition_image_layout(cmd, tex.image.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, mips);
    });
    ctx_->destroy_buffer(staging);
    if (out_mips) *out_mips = mips;
    textures_.push_back(std::move(tex));
    const TextureId id = static_cast<TextureId>(textures_.size() - 1);
    cache_[rel_path + "#hdr"] = id;
    WARLOK_LOG_INFO("Environment %s: %dx%d, %u mips, SH0 (%.3f %.3f %.3f)", rel_path.c_str(), w, h, mips,
                    out_sh9[0].x, out_sh9[0].y, out_sh9[0].z);
    return id;
}

void TextureManager::set_clamp(TextureId id, bool clamp) {
    if (id == kInvalidTexture || id >= textures_.size()) return;
    if (id == white_id_ || id == orm_id_ || id == black_id_ || id == normal_id_) return;
    textures_[id].sampler = clamp ? sampler_linear_clamp_ : sampler_linear_repeat_;
}

} // namespace warlok::render
