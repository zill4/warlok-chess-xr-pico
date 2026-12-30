#include "ui/ui_canvas.h"
#include "ui/page_painter.h"
#include "render/asset_io.h"
#include "core/log.h"

#include <ft2build.h>
#include FT_FREETYPE_H
#include "stb/stb_image.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>

namespace warlok::ui {

namespace {

uint32_t next_utf8(const std::string& s, size_t& i) {
    const uint8_t c = static_cast<uint8_t>(s[i]);
    if (c < 0x80) { ++i; return c; }
    if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
        uint32_t cp = ((c & 0x1F) << 6) | (static_cast<uint8_t>(s[i + 1]) & 0x3F);
        i += 2;
        return cp;
    }
    if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
        uint32_t cp = ((c & 0x0F) << 12) |
                      ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 6) |
                      (static_cast<uint8_t>(s[i + 2]) & 0x3F);
        i += 3;
        return cp;
    }
    if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
        uint32_t cp = ((c & 0x07) << 18) |
                      ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 12) |
                      ((static_cast<uint8_t>(s[i + 2]) & 0x3F) << 6) |
                      (static_cast<uint8_t>(s[i + 3]) & 0x3F);
        i += 4;
        return cp;
    }
    ++i;
    return '?';
}

// sRGB byte <-> linear float without std::pow in a pixel loop. lin[] is exact. encode() gives the byte whose band the value
// falls in: step[b] is the linear value at which the rounded byte becomes b, found from a 4096-bin first guess.
struct SrgbTables {
    float lin[256];
    float step[257];
    uint8_t guess[4097];
    SrgbTables() {
        auto decode = [](float f) { return f <= 0.04045f ? f / 12.92f : std::pow((f + 0.055f) / 1.055f, 2.4f); };
        for (int i = 0; i < 256; ++i) lin[i] = decode(static_cast<float>(i) / 255.0f);
        step[0] = -1.0f;
        for (int b = 1; b < 256; ++b) step[b] = decode((static_cast<float>(b) - 0.5f) / 255.0f);
        step[256] = 2.0f;
        int b = 0;
        for (int i = 0; i <= 4096; ++i) {
            const float f = static_cast<float>(i) / 4096.0f;
            while (b < 255 && f >= step[b + 1]) ++b;
            guess[i] = static_cast<uint8_t>(b);
        }
    }
    uint8_t encode(float f) const {
        f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
        int b = guess[static_cast<int>(f * 4096.0f)];
        while (f >= step[b + 1]) ++b;
        return static_cast<uint8_t>(b);
    }
};
const SrgbTables& srgb_tables() {
    static const SrgbTables t;
    return t;
}

inline void blend_rgba(uint8_t* dst, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t sa) {
    if (sa == 0) return;
    if (sa == 255) {
        dst[0] = sr; dst[1] = sg; dst[2] = sb; dst[3] = 255;
        return;
    }
    const uint32_t a = sa;
    const uint32_t inv = 255 - a;
    dst[0] = static_cast<uint8_t>((sr * a + dst[0] * inv) / 255);
    dst[1] = static_cast<uint8_t>((sg * a + dst[1] * inv) / 255);
    dst[2] = static_cast<uint8_t>((sb * a + dst[2] * inv) / 255);
    dst[3] = static_cast<uint8_t>(std::min<uint32_t>(255, a + (dst[3] * inv) / 255));
}

// A 64-bit hash of an op and of what it draws with (its words, its mask), eight bytes at a time: two ops with the same
// hash draw the same pixels.
inline uint64_t hash_mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    h *= 0xFF51AFD7ED558CCDull;
    return h ^ (h >> 33);
}
uint64_t hash_bytes(const uint8_t* p, size_t n, uint64_t seed) {
    uint64_t h = hash_mix(seed, n);
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t v;
        std::memcpy(&v, p + i, 8);
        h = hash_mix(h, v);
    }
    uint64_t tail = 0;
    if (i < n) std::memcpy(&tail, p + i, n - i);
    return hash_mix(h, tail);
}

// Glyph advances, shared by every bank (FontBank::glyph_advance): by the font's slot, the size and the character. Latin
// letters (what warm_advances fills, a row a font and size) are kept flat; anything else in a map.
struct SharedAdvances {
    static constexpr int kLatin = 191;   // 32..126 and 160..255
    struct Row { int32_t adv[kLatin]; uint8_t state[kLatin]; };   // state: 0 not known, 1 the advance, 2 no such glyph
    std::mutex m;
    std::unordered_map<uint32_t, std::unique_ptr<Row>> rows;      // slot << 16 | px
    std::unordered_map<uint64_t, std::pair<bool, long>> other;    // slot << 44 | px << 24 | cp
    static int latin_index(uint32_t cp) { return cp >= 32 && cp <= 126 ? static_cast<int>(cp) - 32 : (cp >= 160 && cp <= 255 ? static_cast<int>(cp) - 160 + 95 : -1); }
    // Under m.
    bool find(int slot, int px, uint32_t cp, std::pair<bool, long>& out) {
        const int li = latin_index(cp);
        if (li >= 0) {
            auto it = rows.find((static_cast<uint32_t>(slot) << 16) | static_cast<uint32_t>(px));
            if (it == rows.end() || it->second->state[li] == 0) return false;
            out = { it->second->state[li] == 1, static_cast<long>(it->second->adv[li]) };
            return true;
        }
        auto it = other.find((static_cast<uint64_t>(static_cast<uint32_t>(slot)) << 44) | (static_cast<uint64_t>(static_cast<uint32_t>(px)) << 24) | cp);
        if (it == other.end()) return false;
        out = it->second;
        return true;
    }
    void put(int slot, int px, uint32_t cp, const std::pair<bool, long>& v) {
        const int li = latin_index(cp);
        if (li >= 0) {
            auto& row = rows[(static_cast<uint32_t>(slot) << 16) | static_cast<uint32_t>(px)];
            if (!row) { row = std::make_unique<Row>(); std::memset(row.get(), 0, sizeof(Row)); }
            row->adv[li] = static_cast<int32_t>(v.second);
            row->state[li] = v.first ? 1 : 2;
            return;
        }
        other.emplace((static_cast<uint64_t>(static_cast<uint32_t>(slot)) << 44) | (static_cast<uint64_t>(static_cast<uint32_t>(px)) << 24) | cp, v);
    }
};
SharedAdvances& shared_advances() {
    static SharedAdvances s;
    return s;
}

inline Rect rect_and(const Rect& a, const Rect& b) {
    const int x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
    const int x1 = std::min(a.x + a.w, b.x + b.w), y1 = std::min(a.y + a.h, b.y + b.h);
    return x1 > x0 && y1 > y0 ? Rect{ x0, y0, x1 - x0, y1 - y0 } : Rect{};
}
inline Rect rect_or(const Rect& a, const Rect& b) {
    if (a.w <= 0 || a.h <= 0) return b;
    if (b.w <= 0 || b.h <= 0) return a;
    const int x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
    const int x1 = std::max(a.x + a.w, b.x + b.w), y1 = std::max(a.y + a.h, b.y + b.h);
    return { x0, y0, x1 - x0, y1 - y0 };
}

float ms_between(std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b) {
    return std::chrono::duration<float, std::milli>(b - a).count();
}

// Paints drawn where they are called (no painter), counted under WARLOK_PAINT_LOG. Frame thread only: a canvas with a
// texture is cleared and committed there.
UiCanvas::DirectTotals g_direct;
bool direct_log() {
    static const bool on = std::getenv("WARLOK_PAINT_LOG") != nullptr;
    return on;
}

} // namespace

FontBank::~FontBank() {
    shutdown();
}

bool FontBank::init(const FontBank* share_bytes_with) {
    FT_Library lib = nullptr;
    if (FT_Init_FreeType(&lib) != 0) {
        WARLOK_LOG_ERROR("FT_Init_FreeType failed");
        return false;
    }
    ft_lib_ = lib;

    static const char* kFontFiles[11] = {
        "fonts/BodoniModa_72pt-Regular.ttf",    // Display
        "fonts/BebasNeue-Regular.ttf",          // Title
        "fonts/Poppins-SemiBold.ttf",           // Body
        "fonts/SpaceMono-Bold.ttf",             // Mono
        "fonts/Silkscreen-Regular.ttf",         // Pixel
        "fonts/BodoniModa_72pt-Medium.ttf",     // SerifMed
        "fonts/BodoniModa_28pt-Regular.ttf",    // Serif
        "fonts/Poppins-Medium.ttf",             // PoppinsMed
        "fonts/PlayfairDisplay-BlackItalic.ttf", // Drama
        "fonts/NotoSansSymbols2-Regular.ttf",   // Fallback 1: card suits & stars
        "fonts/NotoSansSC-Subset.ttf",          // Fallback 2: Simplified Chinese
    };
    static const char* kAltFiles[11] = {
        "Art/Fonts/BodoniModa_72pt-Regular.ttf",
        "Art/Fonts/BebasNeue-Regular.ttf",
        "Art/Fonts/Poppins-SemiBold.ttf",
        "Art/Fonts/SpaceMono-Bold.ttf",
        "Art/Fonts/Silkscreen-Regular.ttf",
        "Art/Fonts/BodoniModa_72pt-Medium.ttf",
        "Art/Fonts/BodoniModa_28pt-Regular.ttf",
        "Art/Fonts/Poppins-Medium.ttf",
        "Art/Fonts/PlayfairDisplay-BlackItalic.ttf",
        "fonts/NotoSansSymbols2-Regular.ttf",
        "fonts/NotoSansSC-Regular.ttf",
    };

    int loaded = 0;
    for (int i = 0; i < 11; ++i) {
        if (share_bytes_with) {
            faces_[i].bytes = share_bytes_with->faces_[i].bytes;   // the same file, read once: FreeType only reads it
        } else {
            auto bytes = std::make_shared<std::vector<uint8_t>>();
            if (!warlok::io::read_asset(kFontFiles[i], *bytes)) {
                warlok::io::read_asset(kAltFiles[i], *bytes);
            }
            faces_[i].bytes = std::move(bytes);
        }
        if (faces_[i].bytes && !faces_[i].bytes->empty()) {
            FT_Face face = nullptr;
            if (FT_New_Memory_Face(lib, faces_[i].bytes->data(),
                                   static_cast<FT_Long>(faces_[i].bytes->size()), 0, &face) == 0) {
                faces_[i].ft_face = face;
                ++loaded;
            }
        }
    }
    WARLOK_LOG_INFO("FontBank loaded %d/11 FreeType faces%s", loaded, share_bytes_with ? " (font files shared with another bank)" : "");
    return loaded > 0;
}

void FontBank::shutdown() {
    for (auto& f : faces_) {
        if (f.ft_face) {
            FT_Done_Face(static_cast<FT_Face>(f.ft_face));
            f.ft_face = nullptr;
        }
        f.bytes.reset();
    }
    if (ft_lib_) {
        FT_Done_FreeType(static_cast<FT_Library>(ft_lib_));
        ft_lib_ = nullptr;
    }
    img_cache_.clear();
    glyphs_.clear();
    advances_.clear();
    face_for_.clear();
    mask_cache_.clear();
    mask_cache_bytes_ = 0;
}

// load_cpu_image's read and decode, with no bank: any thread.
bool FontBank::decode_cpu_image(const std::string& asset_rel_path, CpuImage& out) {
    out = CpuImage{};
    std::vector<uint8_t> bytes;
    if (!warlok::io::read_asset(asset_rel_path, bytes) || bytes.empty()) return false;
    int w = 0, h = 0, comp = 0;
    stbi_uc* pix = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &comp, 4);
    if (!pix || w <= 0 || h <= 0) {
        if (pix) stbi_image_free(pix);
        return false;
    }
    out.w = w;
    out.h = h;
    out.rgba.assign(pix, pix + static_cast<size_t>(w) * h * 4);
    stbi_image_free(pix);
    return true;
}

void FontBank::adopt_cpu_image(const std::string& asset_rel_path, CpuImage&& img) {
    if (img_cache_.find(asset_rel_path) != img_cache_.end()) return;   // read here meanwhile: that one stays (pointers to it are out)
    img_cache_.emplace(asset_rel_path, std::move(img));
}

const CpuImage* FontBank::load_cpu_image(const std::string& asset_rel_path) {
    auto it = img_cache_.find(asset_rel_path);
    if (it != img_cache_.end()) return it->second.rgba.empty() ? nullptr : &it->second;
    if (miss_hook_ && miss_hook_(asset_rel_path)) {
        it = img_cache_.find(asset_rel_path);
        if (it != img_cache_.end()) return it->second.rgba.empty() ? nullptr : &it->second;
    }

    const auto t0 = std::chrono::steady_clock::now();
    CpuImage img;
    if (!decode_cpu_image(asset_rel_path, img)) {
        img_cache_[asset_rel_path] = {};
        return nullptr;
    }
    auto [ins, _] = img_cache_.emplace(asset_rel_path, std::move(img));
    if (late_log_) {
        WARLOK_LOG_LATE_LOAD("image %s %.1f ms", asset_rel_path.c_str(),
                             std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    return &ins->second;
}

// A glyph is rasterised once for its face, size and character and kept: a page repaint draws the same few hundred glyphs
// every time, and FreeType's load-and-render for each (twice with a shadow) was a large part of every repaint (E5).
const FontBank::Glyph* FontBank::glyph(void* face_v, int px, uint32_t cp) {
    const GlyphKey key{ face_v, static_cast<uint32_t>(px), cp };
    auto it = glyphs_.find(key);
    if (it != glyphs_.end()) return it->second.ok ? &it->second : nullptr;
    Glyph g;
    FT_Face face = static_cast<FT_Face>(face_v);
    FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(px));
    if (FT_Load_Char(face, cp, FT_LOAD_RENDER) == 0) {
        const FT_Bitmap& bm = face->glyph->bitmap;
        g.ok = true;
        g.w = static_cast<int>(bm.width);
        g.rows = static_cast<int>(bm.rows);
        g.left = face->glyph->bitmap_left;
        g.top = face->glyph->bitmap_top;
        g.advance = face->glyph->advance.x;
        g.cov.resize(static_cast<size_t>(g.w) * g.rows);
        for (int r = 0; r < g.rows; ++r) std::memcpy(&g.cov[static_cast<size_t>(r) * g.w], bm.buffer + r * bm.pitch, static_cast<size_t>(g.w));
    }
    const Glyph& kept = glyphs_.emplace(key, std::move(g)).first->second;
    return kept.ok ? &kept : nullptr;
}

// The advance the measuring calls have always used (FreeType's advance-only load), kept the same way.
bool FontBank::glyph_advance(void* face_v, int px, uint32_t cp, long& out) {
    const GlyphKey key{ face_v, static_cast<uint32_t>(px), cp };
    auto it = advances_.find(key);
    if (it == advances_.end()) {
        // The table every bank shares (the same font file gives the same advance in each), then FreeType.
        int slot = -1;
        for (int i = 0; i < 11; ++i) if (faces_[i].ft_face == face_v) { slot = i; break; }
        SharedAdvances& shared = shared_advances();
        std::pair<bool, long> val{ false, 0L };
        bool found = false;
        if (slot >= 0) {
            std::lock_guard<std::mutex> lock(shared.m);
            found = shared.find(slot, px, cp, val);
        }
        if (!found) {
            FT_Face face = static_cast<FT_Face>(face_v);
            FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(px));
            const bool ok = FT_Load_Char(face, cp, FT_LOAD_ADVANCE_ONLY) == 0;
            val = { ok, ok ? static_cast<long>(face->glyph->advance.x) : 0L };
            if (slot >= 0) {
                std::lock_guard<std::mutex> lock(shared.m);
                shared.put(slot, px, cp, val);
            }
        }
        it = advances_.emplace(key, val).first;
    }
    out = it->second.second;
    return it->second.first;
}

void FontBank::warm_advances(FontRole role, int px_size) {
    void* face = faces_[static_cast<int>(role)].ft_face;
    if (!face) return;
    long adv = 0;
    for (uint32_t cp = 32; cp < 256; ++cp) {
        if (cp >= 127 && cp < 160) continue;
        if (FT_Get_Char_Index(static_cast<FT_Face>(face), cp) == 0) continue;   // a fallback face draws it: measured when met
        glyph_advance(face, px_size, cp, adv);
    }
    advances_.clear();   // this bank's own copies: the shared table has them, and this bank may never draw at these sizes
}

void* FontBank::find_face_for_codepoint(FontRole role, uint32_t cp) {
    const uint64_t fkey = (static_cast<uint64_t>(role) << 32) | cp;
    if (auto it = face_for_.find(fkey); it != face_for_.end()) return it->second;
    void* found = find_face_uncached(role, cp);
    face_for_.emplace(fkey, found);
    return found;
}

void* FontBank::find_face_uncached(FontRole role, uint32_t cp) {
    const int primary = static_cast<int>(role);
    if (faces_[primary].ft_face && FT_Get_Char_Index(static_cast<FT_Face>(faces_[primary].ft_face), cp) != 0) {
        return faces_[primary].ft_face;
    }
    // Check Symbols2, then CJK, then Body fallback
    const int order[3] = { 9, 10, 2 };
    for (int idx : order) {
        if (faces_[idx].ft_face && FT_Get_Char_Index(static_cast<FT_Face>(faces_[idx].ft_face), cp) != 0) {
            return faces_[idx].ft_face;
        }
    }
    return faces_[primary].ft_face ? faces_[primary].ft_face : faces_[2].ft_face;
}

int FontBank::measure_text_width(FontRole role, int px_size, const std::string& utf8) {
    int width = 0;
    size_t i = 0;
    while (i < utf8.size()) {
        uint32_t cp = next_utf8(utf8, i);
        if (cp == '\n') break;
        void* face = find_face_for_codepoint(role, cp);
        if (!face) continue;
        long adv = 0;
        if (glyph_advance(face, std::max(px_size, 8), cp, adv)) width += static_cast<int>(adv >> 6);
    }
    return width;
}

float FontBank::measure_text_ex(FontRole role, int px_size, const std::string& utf8, float tracking_px) {
    float width = 0.0f;
    size_t i = 0;
    while (i < utf8.size()) {
        uint32_t cp = next_utf8(utf8, i);
        if (cp == '\n') break;
        void* face = find_face_for_codepoint(role, cp);
        if (!face) continue;
        long adv = 0;
        if (glyph_advance(face, std::max(px_size, 6), cp, adv)) width += static_cast<float>(adv) / 64.0f + tracking_px;
    }
    return std::max(0.0f, width - tracking_px);
}

// The line box of a mask: the face's ascent and descent at the size, the words' measured width, the outline all round.
TextMask FontBank::text_mask_size(FontRole role, int px_size, const std::string& utf8, float tracking_px, int outline_px) {
    TextMask m;
    FT_Face primary = static_cast<FT_Face>(faces_[static_cast<int>(role)].ft_face);
    if (!primary) primary = static_cast<FT_Face>(faces_[2].ft_face);
    if (!primary || utf8.empty()) return m;
    const int px = std::max(px_size, 6);
    FT_Set_Pixel_Sizes(primary, 0, static_cast<FT_UInt>(px));
    const int asc = static_cast<int>(std::ceil(primary->size->metrics.ascender / 64.0f));
    const int desc = static_cast<int>(std::ceil(-primary->size->metrics.descender / 64.0f));
    const int o = std::max(0, outline_px);
    const float tw = measure_text_ex(role, px, utf8, tracking_px);
    m.w = static_cast<int>(std::ceil(tw)) + 2 * o + 4;
    m.h = asc + desc + 2 * o;
    m.ascent = asc + o;
    return m;
}

TextMask FontBank::render_text_mask(FontRole role, int px_size, const std::string& utf8, float tracking_px, int outline_px) {
    TextMask m;
    FT_Face primary = static_cast<FT_Face>(faces_[static_cast<int>(role)].ft_face);
    if (!primary) primary = static_cast<FT_Face>(faces_[2].ft_face);
    if (!primary || utf8.empty()) return m;
    // The same words at the same size are asked for again every time their page is built: kept, not rasterised again.
    char head[48];
    std::snprintf(head, sizeof(head), "%d/%d/%.3f/%d/", static_cast<int>(role), px_size, static_cast<double>(tracking_px), outline_px);
    const std::string cache_key = head + utf8;
    if (auto hit = mask_cache_.find(cache_key); hit != mask_cache_.end()) return hit->second;
    m = text_mask_size(role, px_size, utf8, tracking_px, outline_px);
    const int px = std::max(px_size, 6);
    const int o = std::max(0, outline_px);
    m.a.assign(static_cast<size_t>(m.w) * m.h, 0);
    float pen = static_cast<float>(o + 1);
    size_t i = 0;
    while (i < utf8.size()) {
        uint32_t cp = next_utf8(utf8, i);
        if (cp == '\n') break;
        void* face = find_face_for_codepoint(role, cp);
        if (!face) continue;
        const Glyph* g = glyph(face, px, cp);
        if (!g) continue;
        const int gx = static_cast<int>(std::lround(pen)) + g->left;
        const int gy = m.ascent - g->top;
        for (int r = 0; r < g->rows; ++r) {
            const int y = gy + r;
            if (y < 0 || y >= m.h) continue;
            for (int c = 0; c < g->w; ++c) {
                const int x = gx + c;
                if (x < 0 || x >= m.w) continue;
                uint8_t& d = m.a[static_cast<size_t>(y) * m.w + x];
                d = std::max(d, g->cov[static_cast<size_t>(r) * g->w + c]);
            }
        }
        pen += static_cast<float>(g->advance) / 64.0f + tracking_px;
    }
    // The outline: Slate draws the glyphs' outline in the same ink, so the stroke thickens by N px all round.
    if (o > 0) {
        std::vector<uint8_t> src = m.a;
        for (int y = 0; y < m.h; ++y) {
            for (int x = 0; x < m.w; ++x) {
                uint8_t best = src[static_cast<size_t>(y) * m.w + x];
                for (int dy = -o; dy <= o; ++dy) {
                    const int yy = y + dy;
                    if (yy < 0 || yy >= m.h) continue;
                    for (int dx = -o; dx <= o; ++dx) {
                        const int xx = x + dx;
                        if (xx < 0 || xx >= m.w || dx * dx + dy * dy > o * o + o) continue;
                        best = std::max(best, src[static_cast<size_t>(yy) * m.w + xx]);
                    }
                }
                m.a[static_cast<size_t>(y) * m.w + x] = best;
            }
        }
    }
    if (mask_cache_bytes_ > (8u << 20)) { mask_cache_.clear(); mask_cache_bytes_ = 0; }
    mask_cache_bytes_ += m.a.size();
    mask_cache_.emplace(cache_key, m);
    return m;
}

void FontBank::draw_text(uint8_t* dst_rgba, int dst_w, int dst_h,
                         FontRole role, int px_size, const std::string& utf8,
                         int x, int y, int max_w, Align align, Color color, bool shadow) {
    if (!dst_rgba || utf8.empty()) return;
    const int tw = measure_text_width(role, px_size, utf8);
    int pen_x = x;
    if (align == Align::Center && max_w > 0) pen_x = x + (max_w - tw) / 2;
    else if (align == Align::Right && max_w > 0) pen_x = x + (max_w - tw);

    const int baseline = y + static_cast<int>(px_size * 0.82f);

    auto render_pass = [&](int ox, int oy, Color c) {
        int cx = pen_x + ox;
        size_t i = 0;
        while (i < utf8.size()) {
            uint32_t cp = next_utf8(utf8, i);
            if (cp == '\n') break;
            void* face = find_face_for_codepoint(role, cp);
            if (!face) continue;
            const Glyph* g = glyph(face, std::max(px_size, 8), cp);
            if (!g) continue;

            const int gx = cx + g->left;
            const int gy = baseline + oy - g->top;

            for (int r = 0; r < g->rows; ++r) {
                const int py = gy + r;
                if (py < 0 || py >= dst_h) continue;
                const uint8_t* row = &g->cov[static_cast<size_t>(r) * g->w];
                for (int col = 0; col < g->w; ++col) {
                    const int px = gx + col;
                    if (px < 0 || px >= dst_w) continue;
                    const uint8_t cov = row[col];
                    if (cov == 0) continue;
                    const uint8_t sa = static_cast<uint8_t>((static_cast<uint32_t>(cov) * c.a) / 255);
                    blend_rgba(&dst_rgba[(py * dst_w + px) * 4], c.r, c.g, c.b, sa);
                }
            }
            cx += static_cast<int>(g->advance >> 6);
            if (max_w > 0 && (cx - pen_x) > max_w + 64) break;
        }
    };

    if (shadow) {
        render_pass(2, 2, Color::rgba(0, 0, 0, static_cast<uint8_t>(color.a * 0.65f)));
    }
    render_pass(0, 0, color);
}

bool UiCanvas::init(render::TextureManager* tex_mgr, FontBank* fonts, uint32_t width, uint32_t height) {
    tex_mgr_ = tex_mgr;
    fonts_ = fonts;
    w_ = width;
    h_ = height;
    pixels_.assign(static_cast<size_t>(w_) * h_ * 4, 0);
    if (!tex_mgr_) {   // CPU only: no texture, commit() does nothing
        tex_id_ = render::kInvalidTexture;
        dirty_ = true;
        return true;
    }
    tex_id_ = tex_mgr_->create_dynamic_rgba8(w_, h_, true);
    clear_tex_ = tex_mgr_->default_clear();
    dirty_ = true;
    return tex_id_ != render::kInvalidTexture;
}

void UiCanvas::clear(Color c) {
    if (route_) { route_->clear(c); return; }
    clear_layers();
    groups_.clear();
    group_break_ = true;
    if (recording()) {
        begin_list();
        PaintOp op;
        op.kind = PaintOp::kClear;
        op.c = c;
        op.r = { 0, 0, static_cast<int>(w_), static_cast<int>(h_) };
        record(op);
        return;
    }
    buttons_.clear();
    if (tex_mgr_ && direct_log()) { record_t0_ = std::chrono::steady_clock::now(); direct_timed_ = true; }
    const size_t n = static_cast<size_t>(w_) * h_;
    const uint8_t px[4] = { c.r, c.g, c.b, c.a };
    uint32_t word;
    std::memcpy(&word, px, 4);
    uint32_t* out = reinterpret_cast<uint32_t*>(pixels_.data());
    std::fill(out, out + n, word);
    dirty_ = true;
}

// A page's fixed underlay (the lid's glass and its glow), painted once and copied in at the start of each repaint.
void UiCanvas::clear_to(const std::vector<uint8_t>& px) {
    if (route_) { route_->clear_to(px); return; }
    if (!recording()) clear_layers();   // (recording: the list's own clear_to below does it)
    if (recording()) {
        // The list keeps the pixels: one copy of this vector for as long as the page code passes the same one.
        if (clear_src_ != &px || !clear_copy_ || clear_copy_->size() != px.size()) {
            clear_src_ = &px;
            clear_copy_ = std::make_shared<const std::vector<uint8_t>>(px);
        }
        clear_to(clear_copy_);
        return;
    }
    buttons_.clear();
    if (tex_mgr_ && direct_log()) { record_t0_ = std::chrono::steady_clock::now(); direct_timed_ = true; }
    if (px.size() == pixels_.size()) std::memcpy(pixels_.data(), px.data(), px.size());
    dirty_ = true;
}

void UiCanvas::clear_to(std::shared_ptr<const std::vector<uint8_t>> px) {
    if (!px) return;
    if (route_) { route_->clear_to(std::move(px)); return; }
    if (!recording()) { clear_to(*px); return; }
    clear_layers();
    begin_list();
    if (px->size() != static_cast<size_t>(w_) * h_ * 4) return;
    PaintOp op;
    op.kind = PaintOp::kClearTo;
    op.r = { 0, 0, static_cast<int>(w_), static_cast<int>(h_) };
    op.ref = static_cast<int>(rec_->buffers.size());
    rec_->buffers.push_back(std::move(px));
    record(op);
}

void UiCanvas::blend_pixel(int x, int y, Color c) {
    if (x < 0 || y < 0 || x >= static_cast<int>(w_) || y >= static_cast<int>(h_)) return;
    blend_rgba(&pixels_[(static_cast<size_t>(y) * w_ + x) * 4], c.r, c.g, c.b, c.a);
}

void UiCanvas::fill_rect(Rect r, Color c) {
    if (route_) { route_->fill_rect(r, c); return; }
    if (recording()) {
        if (c.a == 0) return;
        PaintOp op;
        op.kind = PaintOp::kFillRect;
        op.r = r;
        op.c = c;
        record(op);
        return;
    }
    const int x0 = std::max(0, r.x);
    const int y0 = std::max(0, r.y);
    const int x1 = std::min(static_cast<int>(w_), r.x + r.w);
    const int y1 = std::min(static_cast<int>(h_), r.y + r.h);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            blend_rgba(&pixels_[(static_cast<size_t>(y) * w_ + x) * 4], c.r, c.g, c.b, c.a);
        }
    }
    dirty_ = true;
}

void UiCanvas::fill_gradient_v(Rect r, Color top, Color bottom) {
    if (route_) { route_->fill_gradient_v(r, top, bottom); return; }
    if (recording()) {
        PaintOp op;
        op.kind = PaintOp::kGradV;
        op.r = r;
        op.c = top;
        op.c2 = bottom;
        record(op);
        return;
    }
    const int x0 = std::max(0, r.x);
    const int y0 = std::max(0, r.y);
    const int x1 = std::min(static_cast<int>(w_), r.x + r.w);
    const int y1 = std::min(static_cast<int>(h_), r.y + r.h);
    const float inv_h = (r.h > 1) ? (1.0f / static_cast<float>(r.h - 1)) : 0.0f;
    for (int y = y0; y < y1; ++y) {
        const float t = std::clamp((y - r.y) * inv_h, 0.0f, 1.0f);
        Color c{
            static_cast<uint8_t>(top.r + (bottom.r - top.r) * t),
            static_cast<uint8_t>(top.g + (bottom.g - top.g) * t),
            static_cast<uint8_t>(top.b + (bottom.b - top.b) * t),
            static_cast<uint8_t>(top.a + (bottom.a - top.a) * t),
        };
        for (int x = x0; x < x1; ++x) {
            blend_rgba(&pixels_[(static_cast<size_t>(y) * w_ + x) * 4], c.r, c.g, c.b, c.a);
        }
    }
    dirty_ = true;
}

void UiCanvas::fill_rounded_rect(Rect r, int radius, Color c) {
    if (route_) { route_->fill_rounded_rect(r, radius, c); return; }
    if (recording()) {
        if (c.a == 0) return;
        PaintOp op;
        op.kind = PaintOp::kRoundRect;
        op.r = r;
        op.i0 = radius;
        op.c = c;
        record(op);
        return;
    }
    const int rad = std::clamp(radius, 0, std::min(r.w, r.h) / 2);
    const int x0 = std::max(0, r.x);
    const int y0 = std::max(0, r.y);
    const int x1 = std::min(static_cast<int>(w_), r.x + r.w);
    const int y1 = std::min(static_cast<int>(h_), r.y + r.h);

    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            int dx = 0, dy = 0;
            if (x < r.x + rad) dx = (r.x + rad) - x;
            else if (x >= r.x + r.w - rad) dx = x - (r.x + r.w - rad - 1);
            if (y < r.y + rad) dy = (r.y + rad) - y;
            else if (y >= r.y + r.h - rad) dy = y - (r.y + r.h - rad - 1);
            if (dx * dx + dy * dy <= rad * rad) {
                blend_rgba(&pixels_[(static_cast<size_t>(y) * w_ + x) * 4], c.r, c.g, c.b, c.a);
            }
        }
    }
    dirty_ = true;
}

void UiCanvas::stroke_rounded_rect(Rect r, int radius, int thickness, Color c) {
    if (route_) { route_->stroke_rounded_rect(r, radius, thickness, c); return; }
    if (recording()) {
        if (c.a == 0) return;
        PaintOp op;
        op.kind = PaintOp::kStrokeRound;
        op.r = r;
        op.i0 = radius;
        op.i1 = thickness;
        op.c = c;
        record(op);
        return;
    }
    const int rad = std::clamp(radius, 0, std::min(r.w, r.h) / 2);
    const int t = std::max(1, thickness);
    const int x0 = std::max(0, r.x);
    const int y0 = std::max(0, r.y);
    const int x1 = std::min(static_cast<int>(w_), r.x + r.w);
    const int y1 = std::min(static_cast<int>(h_), r.y + r.h);

    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            int dx = 0, dy = 0;
            if (x < r.x + rad) dx = (r.x + rad) - x;
            else if (x >= r.x + r.w - rad) dx = x - (r.x + r.w - rad - 1);
            if (y < r.y + rad) dy = (r.y + rad) - y;
            else if (y >= r.y + r.h - rad) dy = y - (r.y + r.h - rad - 1);
            if (dx > 0 && dy > 0) {
                const float d = std::sqrt(static_cast<float>(dx * dx + dy * dy));
                if (d <= rad && d >= rad - t) {
                    blend_rgba(&pixels_[(static_cast<size_t>(y) * w_ + x) * 4], c.r, c.g, c.b, c.a);
                }
            } else {
                const bool edge = (x < r.x + t || x >= r.x + r.w - t || y < r.y + t || y >= r.y + r.h - t);
                if (edge) {
                    blend_rgba(&pixels_[(static_cast<size_t>(y) * w_ + x) * 4], c.r, c.g, c.b, c.a);
                }
            }
        }
    }
    dirty_ = true;
}

void UiCanvas::draw_image(Rect r, const CpuImage* img, bool cover, uint8_t alpha) {
    if (route_) { route_->draw_image(r, img, cover, alpha); return; }
    if (!img || img->w <= 0 || img->h <= 0 || r.w <= 0 || r.h <= 0) return;
    if (recording()) {
        if (alpha == 0) return;
        PaintOp op;
        op.kind = PaintOp::kImage;
        op.r = r;
        op.flags = cover ? 1 : 0;
        op.alpha = alpha;
        if (!rec_) record_open();
        op.ref = static_cast<int>(rec_->images.size());
        rec_->images.push_back(img);
        record(op);
        return;
    }
    const float dst_aspect = static_cast<float>(r.w) / static_cast<float>(r.h);
    const float src_aspect = static_cast<float>(img->w) / static_cast<float>(img->h);

    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    if (cover) {
        if (src_aspect > dst_aspect) {
            const float keep = dst_aspect / src_aspect;
            u0 = 0.5f - 0.5f * keep; u1 = 0.5f + 0.5f * keep;
        } else {
            const float keep = src_aspect / dst_aspect;
            v0 = 0.5f - 0.5f * keep; v1 = 0.5f + 0.5f * keep;
        }
    }

    const int x0 = std::max(0, r.x);
    const int y0 = std::max(0, r.y);
    const int x1 = std::min(static_cast<int>(w_), r.x + r.w);
    const int y1 = std::min(static_cast<int>(h_), r.y + r.h);
    if (x1 <= x0 || y1 <= y0) return;

    // Area-averaged box downsampling when shrinking (keeps small card thumbnails & text crisp instead of point-sampled
    // nearest-neighbor aliasing), with the direct copy fast path when 1:1 or upscaling (Playtest 29).
    const float sx_step = (u1 - u0) * static_cast<float>(img->w) / static_cast<float>(r.w);
    const float sy_step = (v1 - v0) * static_cast<float>(img->h) / static_cast<float>(r.h);
    const bool downsample = sx_step > 1.25f || sy_step > 1.25f;
    if (downsample) {
        const int dw = x1 - x0;
        std::vector<int> sx0s(static_cast<size_t>(dw)), sx1s(static_cast<size_t>(dw));
        for (int x = x0; x < x1; ++x) {
            const float ua = u0 + (u1 - u0) * (static_cast<float>(x - r.x) / static_cast<float>(r.w));
            const float ub = u0 + (u1 - u0) * (static_cast<float>(x - r.x + 1) / static_cast<float>(r.w));
            const int a = std::clamp(static_cast<int>(std::floor(ua * img->w)), 0, img->w - 1);
            const int b = std::clamp(static_cast<int>(std::ceil(ub * img->w)), a + 1, img->w);
            sx0s[static_cast<size_t>(x - x0)] = a;
            sx1s[static_cast<size_t>(x - x0)] = b;
        }
        for (int y = y0; y < y1; ++y) {
            const float va = v0 + (v1 - v0) * (static_cast<float>(y - r.y) / static_cast<float>(r.h));
            const float vb = v0 + (v1 - v0) * (static_cast<float>(y - r.y + 1) / static_cast<float>(r.h));
            const int sy0 = std::clamp(static_cast<int>(std::floor(va * img->h)), 0, img->h - 1);
            const int sy1 = std::clamp(static_cast<int>(std::ceil(vb * img->h)), sy0 + 1, img->h);
            uint8_t* dp = &pixels_[(static_cast<size_t>(y) * w_ + x0) * 4];
            for (int x = x0; x < x1; ++x, dp += 4) {
                const int sx0 = sx0s[static_cast<size_t>(x - x0)];
                const int sx1 = sx1s[static_cast<size_t>(x - x0)];
                uint32_t sr = 0, sg = 0, sb = 0, sa = 0;
                const uint32_t cnt = static_cast<uint32_t>((sy1 - sy0) * (sx1 - sx0));
                for (int sy = sy0; sy < sy1; ++sy) {
                    const uint8_t* sp = &img->rgba[(static_cast<size_t>(sy) * img->w + sx0) * 4];
                    for (int sx = sx0; sx < sx1; ++sx, sp += 4) {
                        sr += sp[0]; sg += sp[1]; sb += sp[2]; sa += sp[3];
                    }
                }
                const uint32_t half = cnt >> 1;
                const uint8_t r8 = static_cast<uint8_t>((sr + half) / cnt);
                const uint8_t g8 = static_cast<uint8_t>((sg + half) / cnt);
                const uint8_t b8 = static_cast<uint8_t>((sb + half) / cnt);
                const uint8_t a8 = static_cast<uint8_t>((sa + half) / cnt);
                if (alpha == 255 && a8 == 255) { dp[0] = r8; dp[1] = g8; dp[2] = b8; dp[3] = 255; continue; }
                const uint8_t a = static_cast<uint8_t>((static_cast<uint32_t>(a8) * alpha) / 255);
                blend_rgba(dp, r8, g8, b8, a);
            }
        }
    } else {
        std::vector<int> sxs(static_cast<size_t>(x1 - x0));
        for (int x = x0; x < x1; ++x) {
            const float u = u0 + (u1 - u0) * (static_cast<float>(x - r.x) / static_cast<float>(r.w));
            sxs[static_cast<size_t>(x - x0)] = std::clamp(static_cast<int>(u * img->w), 0, img->w - 1);
        }
        for (int y = y0; y < y1; ++y) {
            const float v = v0 + (v1 - v0) * (static_cast<float>(y - r.y) / static_cast<float>(r.h));
            const int sy = std::clamp(static_cast<int>(v * img->h), 0, img->h - 1);
            const uint8_t* srow = &img->rgba[static_cast<size_t>(sy) * img->w * 4];
            uint8_t* dp = &pixels_[(static_cast<size_t>(y) * w_ + x0) * 4];
            for (int x = x0; x < x1; ++x, dp += 4) {
                const uint8_t* sp = srow + static_cast<size_t>(sxs[static_cast<size_t>(x - x0)]) * 4;
                if (alpha == 255 && sp[3] == 255) { std::memcpy(dp, sp, 4); continue; }
                const uint8_t a = static_cast<uint8_t>((static_cast<uint32_t>(sp[3]) * alpha) / 255);
                blend_rgba(dp, sp[0], sp[1], sp[2], a);
            }
        }
    }
    dirty_ = true;
}

void UiCanvas::draw_text_mask(const TextMask& m, int x, int y, Color c) {
    if (route_) { route_->draw_text_mask(m, x, y, c); return; }
    if (recording()) {
        if (m.w <= 0 || m.h <= 0 || c.a == 0 || m.a.size() < static_cast<size_t>(m.w) * m.h) return;
        PaintOp op;
        op.kind = PaintOp::kMask;
        op.r = { x, y, m.w, m.h };
        op.c = c;
        // One copy of a mask for as long as pages keep drawing it: found again by what it holds.
        uint64_t mh = hash_bytes(m.a.data(), m.a.size(), 0x4D41534Bull);
        mh = hash_mix(mh, (static_cast<uint64_t>(static_cast<uint32_t>(m.w)) << 32) | static_cast<uint32_t>(m.h));
        std::shared_ptr<const TextMask> kept;
        if (auto it = rec_masks_.find(mh); it != rec_masks_.end()) kept = it->second;
        else {
            if (auto was = kept_masks_.find(mh); was != kept_masks_.end()) kept = was->second;
            else kept = std::make_shared<const TextMask>(m);
            rec_masks_.emplace(mh, kept);
        }
        if (!rec_) record_open();
        op.hash = mh;   // record() mixes the rest in
        op.ref = static_cast<int>(rec_->masks.size());
        rec_->masks.push_back(std::move(kept));
        record(op);
        return;
    }
    for (int my = 0; my < m.h; ++my) {
        const int py = y + my;
        if (py < 0 || py >= static_cast<int>(h_)) continue;
        for (int mx = 0; mx < m.w; ++mx) {
            const int px = x + mx;
            if (px < 0 || px >= static_cast<int>(w_)) continue;
            const uint8_t cov = m.a[static_cast<size_t>(my) * m.w + mx];
            if (!cov) continue;
            blend_rgba(&pixels_[(static_cast<size_t>(py) * w_ + px) * 4], c.r, c.g, c.b,
                       static_cast<uint8_t>((static_cast<uint32_t>(cov) * c.a) / 255));
        }
    }
    dirty_ = true;
}

void UiCanvas::draw_text_tracked(FontRole role, int px_size, const std::string& utf8, float tracking_px, int outline_px, int x, int y, Color c) {
    if (route_) { route_->draw_text_tracked(role, px_size, utf8, tracking_px, outline_px, x, y, c); return; }
    if (!fonts_ || utf8.empty()) return;
    if (recording()) {
        const TextMask box = fonts_->text_mask_size(role, px_size, utf8, tracking_px, outline_px);
        if (box.w <= 0 || box.h <= 0 || c.a == 0) return;
        PaintOp op;
        op.kind = PaintOp::kTextMask;
        op.r = { x, y, box.w, box.h };   // a mask touches nothing outside its box (draw_text_mask)
        op.c = c;
        op.i0 = static_cast<int>(role);
        op.i1 = px_size;
        op.f[0] = tracking_px;
        op.f[1] = static_cast<float>(outline_px);
        if (!rec_) record_open();
        op.ref = static_cast<int>(rec_->strings.size());
        rec_->strings.push_back(utf8);
        record(op);
        return;
    }
    draw_text_mask(fonts_->render_text_mask(role, px_size, utf8, tracking_px, outline_px), x, y, c);
}

void UiCanvas::draw_text(FontRole role, int px_size, const std::string& utf8,
                         int x, int y, int max_w, Align align, Color c, bool shadow) {
    if (route_) { route_->draw_text(role, px_size, utf8, x, y, max_w, align, c, shadow); return; }
    if (!fonts_) return;
    if (recording()) {
        if (utf8.empty()) return;
        PaintOp op;
        op.kind = PaintOp::kText;
        op.r = { x, y, max_w, 0 };
        op.i0 = static_cast<int>(role);
        op.i1 = px_size;
        op.flags = static_cast<uint8_t>((shadow ? 1 : 0) | (static_cast<int>(align) << 1));
        op.c = c;
        // Every pixel the words can touch, generously: the pen's start as FontBank::draw_text places it, the measured
        // width, and a full size all round for bearings, accents, descenders and the shadow.
        const int tw = fonts_->measure_text_width(role, px_size, utf8);
        int pen_x = x;
        if (align == Align::Center && max_w > 0) pen_x = x + (max_w - tw) / 2;
        else if (align == Align::Right && max_w > 0) pen_x = x + (max_w - tw);
        const int p = std::max(px_size, 8);
        op.bounds = { pen_x - p - 2, y - p, tw + 2 * p + 6, 3 * p + 6 };
        if (!rec_) record_open();
        op.ref = static_cast<int>(rec_->strings.size());
        rec_->strings.push_back(utf8);
        record(op);
        return;
    }
    fonts_->draw_text(pixels_.data(), static_cast<int>(w_), static_cast<int>(h_),
                      role, px_size, utf8, x, y, max_w, align, c, shadow);
    dirty_ = true;
}

void UiCanvas::draw_text_wrapped(FontRole role, int px_size, const std::string& utf8,
                                 Rect box, Color c, int line_gap, bool shadow) {
    if (!fonts_ || utf8.empty()) return;
    int cy = box.y;
    std::string line;
    size_t pos = 0;
    while (pos < utf8.size() && cy + px_size <= box.y + box.h) {
        if (utf8[pos] == '\n') {
            if (!line.empty()) draw_text(role, px_size, line, box.x, cy, box.w, Align::Left, c, shadow);
            line.clear();
            cy += px_size + line_gap;
            ++pos;
            continue;
        }
        size_t next_sp = utf8.find_first_of(" \n", pos);
        if (next_sp == std::string::npos) next_sp = utf8.size();
        std::string word = utf8.substr(pos, next_sp - pos);
        std::string cand = line.empty() ? word : (line + " " + word);
        if (!line.empty() && fonts_->measure_text_width(role, px_size, cand) > box.w) {
            draw_text(role, px_size, line, box.x, cy, box.w, Align::Left, c, shadow);
            cy += px_size + line_gap;
            line = word;
        } else {
            line = cand;
        }
        pos = next_sp;
        if (pos < utf8.size() && utf8[pos] == ' ') ++pos;
    }
    if (!line.empty() && cy + px_size <= box.y + box.h) {
        draw_text(role, px_size, line, box.x, cy, box.w, Align::Left, c, shadow);
    }
}

void UiCanvas::draw_vfd(Rect r, const std::string& digits, Color glow_col) {
    // Dark recessed casino vacuum fluorescent display tube
    fill_rounded_rect(r, 8, Color::hex(0x0B090D, 250));
    stroke_rounded_rect(r, 8, 2, Color::hex(0x463925, 255));
    const int px = std::clamp(static_cast<int>(r.h * 0.68f), 18, 92);
    draw_text(FontRole::Mono, px, digits, r.x + 8, r.y + (r.h - px) / 2 - 2, r.w - 16, Align::Center, glow_col, true);
}

void UiCanvas::frame(Rect r, int t, Color c) {
    fill_rect({ r.x, r.y, r.w, t }, c);
    fill_rect({ r.x, r.y + r.h - t, r.w, t }, c);
    fill_rect({ r.x, r.y + t, t, r.h - 2 * t }, c);
    fill_rect({ r.x + r.w - t, r.y + t, t, r.h - 2 * t }, c);
}

void UiCanvas::draw_image_tinted(Rect r, const CpuImage* img, float tr, float tg, float tb, uint8_t alpha, bool cover) {
    if (route_) { route_->draw_image_tinted(r, img, tr, tg, tb, alpha, cover); return; }
    if (!img || img->w <= 0 || img->h <= 0 || r.w <= 0 || r.h <= 0) return;
    if (recording()) {
        if (alpha == 0) return;
        PaintOp op;
        op.kind = PaintOp::kImageTinted;
        op.r = r;
        op.flags = cover ? 1 : 0;
        op.alpha = alpha;
        op.f[0] = tr; op.f[1] = tg; op.f[2] = tb;
        if (!rec_) record_open();
        op.ref = static_cast<int>(rec_->images.size());
        rec_->images.push_back(img);
        record(op);
        return;
    }
    const float dst_aspect = static_cast<float>(r.w) / static_cast<float>(r.h);
    const float src_aspect = static_cast<float>(img->w) / static_cast<float>(img->h);
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    if (cover) {
        if (src_aspect > dst_aspect) { const float k = dst_aspect / src_aspect; u0 = 0.5f - 0.5f * k; u1 = 0.5f + 0.5f * k; }
        else { const float k = src_aspect / dst_aspect; v0 = 0.5f - 0.5f * k; v1 = 0.5f + 0.5f * k; }
    }
    const int x0 = std::max(0, r.x), y0 = std::max(0, r.y);
    const int x1 = std::min(static_cast<int>(w_), r.x + r.w), y1 = std::min(static_cast<int>(h_), r.y + r.h);
    // Multiply in linear light, as a UMG image tint does, then back to sRGB bytes. Both ways by table (SrgbTables): the
    // page's glass and its scanlines are two passes over every pixel, and nine std::pow a pixel made a lid repaint 80 ms
    // on a desktop CPU (docs/XR_PORT_AUDIT.md E5).
    const SrgbTables& T = srgb_tables();
    if (x1 <= x0 || y1 <= y0) return;
    // The source column of each canvas column, once (not a float divide a pixel).
    std::vector<int> sxs(static_cast<size_t>(x1 - x0));
    for (int x = x0; x < x1; ++x) {
        const float u = u0 + (u1 - u0) * (static_cast<float>(x - r.x) / static_cast<float>(r.w));
        sxs[static_cast<size_t>(x - x0)] = std::clamp(static_cast<int>(u * img->w), 0, img->w - 1);
    }
    // A black source (the lid's scanlines and vignette) only darkens: the result is a function of the source's alpha and
    // the byte under it, so one 64 KB table does a pixel in three lookups. Built once for each alpha it is drawn at.
    struct DarkenTable { int alpha = -1; std::vector<uint8_t> out; };
    static thread_local DarkenTable dark;   // pages are drawn on the painter's thread as well as the frame thread
    auto darken = [&]() -> const uint8_t* {
        if (dark.alpha != alpha) {
            dark.alpha = alpha;
            dark.out.resize(256 * 256);
            for (int sa = 0; sa < 256; ++sa) {
                const float a = (sa / 255.0f) * (alpha / 255.0f);
                for (int d = 0; d < 256; ++d) dark.out[static_cast<size_t>(sa) * 256 + d] = T.encode(T.lin[d] * (1.0f - a) + 0.0f * a);
            }
        }
        return dark.out.data();
    };
    const uint8_t* dark_tab = nullptr;
    const float ka = alpha / 255.0f;
    for (int y = y0; y < y1; ++y) {
        const float v = v0 + (v1 - v0) * (static_cast<float>(y - r.y) / static_cast<float>(r.h));
        const int sy = std::clamp(static_cast<int>(v * img->h), 0, img->h - 1);
        const uint8_t* srow = &img->rgba[static_cast<size_t>(sy) * img->w * 4];
        uint8_t* dp = &pixels_[(static_cast<size_t>(y) * w_ + x0) * 4];
        for (int x = x0; x < x1; ++x, dp += 4) {
            const uint8_t* sp = srow + static_cast<size_t>(sxs[static_cast<size_t>(x - x0)]) * 4;
            if (sp[3] == 0) continue;   // nothing of the source here: the pixel stays as it is
            // Blended in linear light, as UMG draws a world-space widget (the lid's glow falls off as Unreal's does).
            const float a = (sp[3] / 255.0f) * ka;
            if ((sp[0] | sp[1] | sp[2]) == 0) {
                if (!dark_tab) dark_tab = darken();
                const uint8_t* t = dark_tab + static_cast<size_t>(sp[3]) * 256;
                dp[0] = t[dp[0]]; dp[1] = t[dp[1]]; dp[2] = t[dp[2]];
            } else {
                dp[0] = T.encode(T.lin[dp[0]] * (1.0f - a) + T.lin[sp[0]] * tr * a);
                dp[1] = T.encode(T.lin[dp[1]] * (1.0f - a) + T.lin[sp[1]] * tg * a);
                dp[2] = T.encode(T.lin[dp[2]] * (1.0f - a) + T.lin[sp[2]] * tb * a);
            }
            dp[3] = static_cast<uint8_t>(std::min(255.0f, dp[3] + a * (255.0f - dp[3])));
        }
    }
    dirty_ = true;
}

void UiCanvas::hit_region(const std::string& id, Rect r, bool enabled) {
    buttons_.push_back({ id, std::string(), r, enabled });
    group_break_ = true;   // a button's group ends with its hit region (AddHit is the last of a group in Unreal's pages)
}

void UiCanvas::note_group(int depth, Rect b) {
    if (depth == 0 || b.w <= 0 || b.h <= 0) return;   // the glass is no group
    if (group_break_ || groups_.empty() || groups_.back().depth != depth) {
        groups_.push_back({ depth, b });
        group_break_ = false;
        return;
    }
    Rect& r = groups_.back().rect;
    const int x0 = std::min(r.x, b.x), y0 = std::min(r.y, b.y), x1 = std::max(r.x + r.w, b.x + b.w), y1 = std::max(r.y + r.h, b.y + b.h);
    r = { x0, y0, x1 - x0, y1 - y0 };
}

void UiCanvas::button(const std::string& id, Rect r, const std::string& label,
                      bool hovered, bool primary, bool enabled, const std::string& sublabel) {
    if (style_ == ButtonStyle::Phosphor) {
        // The lid's look (LidScreenWidget: Frame + Rule, hover = a faint green fill and the lit frame; a primary is filled
        // phosphor with glass-dark letters, Silkscreen throughout).
        const Color phos = Color::hex(0x39FF88), rule = Color::hex(0x0E3B24), lit = Color::hex(0xCFFFE2), glass = Color::hex(0x010402);
        if (primary) {
            fill_rect(r, enabled ? phos : Color::hex(0x1F7A4C));
        } else if (hovered) {
            fill_rect(r, Color::hex(0x39FF88, 41));
        }
        frame(r, hovered ? 3 : 2, hovered ? lit : (primary ? phos : rule));
        const Color txt = primary ? glass : (enabled ? phos : Color::hex(0x2BBF68));
        const int avail_w = std::max(40, r.w - 28);
        int px = std::clamp(static_cast<int>(r.h * (sublabel.empty() ? 0.34f : 0.28f)), 14, 40);
        while (fonts_ && px > 12 && fonts_->measure_text_width(FontRole::Pixel, px, label) > avail_w) px -= 2;
        if (sublabel.empty()) {
            draw_text(FontRole::Pixel, px, label, r.x + 14, r.y + (r.h - px) / 2, avail_w, Align::Center, txt, false);
        } else {
            draw_text(FontRole::Pixel, px, label, r.x + 14, r.y + r.h / 2 - px - 2, avail_w, Align::Center, txt, false);
            int sub = std::max(12, px * 6 / 10);
            while (fonts_ && sub > 10 && fonts_->measure_text_width(FontRole::Mono, sub, sublabel) > avail_w) sub -= 1;
            draw_text(FontRole::Mono, sub, sublabel, r.x + 14, r.y + r.h / 2 + 6, avail_w, Align::Center,
                      primary ? glass : Color::hex(0x2BBF68), false);
        }
        buttons_.push_back({ id, label, r, enabled });
        return;
    }
    if (style_ == ButtonStyle::Plaque) {
        Color fill = primary ? Color::hex(0x7A1820, 245) : Color::hex(0x0E0A08, 240);
        Color rim = Color::hex(0xC09852);
        int rim_w = 2;
        if (!enabled) { fill = Color::hex(0x0E0A08, 153); rim = Color::hex(0xC09852, 89); }
        else if (hovered) { fill = primary ? Color::hex(0x9C222B, 250) : Color::hex(0x2A1E10, 245); rim = Color::hex(0xF0D890); rim_w = 3; }
        fill_rounded_rect(r, 14, fill);
        stroke_rounded_rect(r, 14, rim_w, rim);
        std::string up = label;
        for (auto& ch : up) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        int px = static_cast<int>(std::lround(button_px_ * 1.08f));
        const int room = std::max(40, r.w - 60);
        while (fonts_ && px > 12 && fonts_->measure_text_ex(FontRole::Body, px, up, 2.0f) > room) px -= 1;
        const Color txt = enabled ? theme::kIvory : (primary ? Color::hex(0x8E8E8A) : Color::hex(0x5A5456));
        if (fonts_) {
            const TextMask m = fonts_->render_text_mask(FontRole::Body, px, up, 2.0f, 0);
            draw_text_mask(m, r.x + (r.w - m.w) / 2, r.y + (r.h - m.h) / 2, txt);
        }
        if (!primary && enabled && hovered) {
            // The hover diamond: 14 px, its left 15 px in from the plaque's edge, on the middle line.
            const int cx = r.x + 15 + 10, cy = r.y + r.h / 2, hh = 10;
            for (int dy = -hh; dy <= hh; ++dy) {
                const int half = hh - std::abs(dy);
                fill_rect({ cx - half, cy + dy, half * 2 + 1, 1 }, Color::hex(0xF0D890));
            }
        }
        buttons_.push_back({ id, label, r, enabled });
        return;
    }
    Color bg = primary ? (hovered ? theme::kCrimsonBright : theme::kCrimson)
                       : (hovered ? Color::hex(0x32293C, 252) : theme::kPanelElevated);
    Color border = primary ? (hovered ? theme::kGoldBright : theme::kGold)
                           : (hovered ? theme::kGoldBright : theme::kGoldDim);
    Color txt = enabled ? theme::kIvory : theme::kMutedText;
    if (!enabled) {
        bg = Color::hex(0x18151D, 210);
        border = Color::hex(0x3E3645, 220);
    }

    fill_rounded_rect(r, 12, bg);
    stroke_rounded_rect(r, 12, hovered ? 4 : 2, border);

    const int avail_w = std::max(40, r.w - 24);
    int main_px = std::clamp(static_cast<int>(r.h * (sublabel.empty() ? 0.42f : 0.34f)), 18, 44);
    while (fonts_ && main_px > 14 && fonts_->measure_text_width(FontRole::Title, main_px, label) > avail_w) {
        main_px -= 2;
    }
    if (sublabel.empty()) {
        draw_text(FontRole::Title, main_px, label, r.x + 12, r.y + (r.h - main_px) / 2 - 2, avail_w, Align::Center, txt);
    } else {
        draw_text(FontRole::Title, main_px, label, r.x + 12, r.y + r.h / 2 - main_px - 2, avail_w, Align::Center, txt);
        int sub_px = std::max(14, main_px * 6 / 10);
        while (fonts_ && sub_px > 12 && fonts_->measure_text_width(FontRole::Body, sub_px, sublabel) > avail_w) {
            sub_px -= 1;
        }
        draw_text(FontRole::Body, sub_px, sublabel, r.x + 12, r.y + r.h / 2 + 6, avail_w, Align::Center, theme::kGold);
    }

    buttons_.push_back({ id, label, r, enabled });
}

void UiCanvas::commit() {
    // A page in layers: the other layers first, so this one's buttons settle on the whole page's paints.
    for (UiCanvas* l : layers_) if (l) l->commit();
    route_ = nullptr;
    if (recording()) { commit_list(); return; }
    if (!dirty_ || !tex_mgr_ || tex_id_ == render::kInvalidTexture) return;
    tex_mgr_->update_dynamic_rgba8(tex_id_, pixels_.data(), w_, h_);
    dirty_ = false;
    shown_blank_ = false;   // drawn where it was called: what is on it isn't known
    if (direct_timed_) {
        // WARLOK_PAINT_LOG: what this paint cost the frame, from its clear to here.
        direct_timed_ = false;
        const float ms = ms_between(record_t0_, std::chrono::steady_clock::now());
        ++stats_.records;
        stats_.record_ms += ms;
        stats_.record_ms_max = std::max(stats_.record_ms_max, ms);
        ++g_direct.n;
        g_direct.ms += ms;
        g_direct.ms_max = std::max(g_direct.ms_max, ms);
        if (ms > 2.0f) WARLOK_LOG_INFO("WARLOK_PAINT direct %s%s%u x %u canvas: %.2f ms on the frame thread", name_.c_str(), name_.empty() ? "" : ", ", w_, h_, ms);
    }
}

UiCanvas::DirectTotals UiCanvas::direct_totals() {
    return g_direct;
}

std::string UiCanvas::hit_test(float u, float v) const {
    const std::vector<UiButton>& list = buttons();   // the page drawn and the page built agree on these
    const int px = static_cast<int>(u * w_);
    const int py = static_cast<int>(v * h_);
    // Reverse order so top-most drawn button wins
    for (auto it = list.rbegin(); it != list.rend(); ++it) {
        if (it->enabled && it->rect.contains(px, py)) {
            return it->id;
        }
    }
    return {};
}

void UiCanvas::fill_slash(float x, float y, float w, float h, Color c, float deg) {
    if (route_) { route_->fill_slash(x, y, w, h, c, deg); return; }
    const float cx = x + w * 0.5f, cy = y + h * 0.5f, a = deg * 3.14159265358979323846f / 180.0f, ca = std::cos(a), sa = std::sin(a);
    const int r = static_cast<int>(std::sqrt(w * w + h * h) * 0.5f) + 2;
    if (recording()) {
        if (c.a == 0) return;
        PaintOp op;
        op.kind = PaintOp::kSlash;
        op.f[0] = x; op.f[1] = y; op.f[2] = w; op.f[3] = h; op.f[4] = deg;
        op.c = c;
        op.r = { static_cast<int>(cx) - r, static_cast<int>(cy) - r, 2 * r, 2 * r };
        record(op);
        return;
    }
    for (int py = static_cast<int>(cy) - r; py < static_cast<int>(cy) + r; ++py) {
        for (int px = static_cast<int>(cx) - r; px < static_cast<int>(cx) + r; px += 1) {
            const float dx = px + 0.5f - cx, dy = py + 0.5f - cy;
            const float lx = dx * ca + dy * sa, ly = -dx * sa + dy * ca;
            if (std::fabs(lx) <= w * 0.5f && std::fabs(ly) <= h * 0.5f) blend_pixel(px, py, c);
        }
    }
    dirty_ = true;
}

// ---- Painted off the frame thread ---------------------------------------------------------------------------------------

void UiCanvas::set_layer_targets(UiCanvas* glass, UiCanvas* words, UiCanvas* floating) {
    layers_ = { glass, words, nullptr, floating };
    for (UiCanvas* l : layers_) if (l) l->layer_parent_ = this;
    route_ = nullptr;
}

void UiCanvas::clear_layers() {
    for (UiCanvas* l : layers_) if (l) l->clear(Color::rgba(0, 0, 0, 0));
}

void UiCanvas::set_painter(PagePainter* painter, const char* name) {
    painter_ = painter && painter->running() ? painter : nullptr;
    name_ = name ? name : "";
    if (painter_ && !mailbox_) mailbox_ = std::make_shared<PagePainter::Mailbox>();
}

// A page starts at its clear: the list kept so far is the page before.
void UiCanvas::begin_list() {
    buttons_.clear();
    rec_ = std::make_shared<PaintList>();
    rec_->w = w_;
    rec_->h = h_;
    rec_masks_.clear();
    record_t0_ = std::chrono::steady_clock::now();
}

// Drawn on after a commit with no clear between: the page so far, and what comes now.
void UiCanvas::record_open() {
    rec_ = last_ ? std::make_shared<PaintList>(*last_) : std::make_shared<PaintList>();
    rec_->w = w_;
    rec_->h = h_;
    record_t0_ = std::chrono::steady_clock::now();
}

void UiCanvas::record(PaintOp op) {
    if (!rec_) record_open();
    const Rect canvas{ 0, 0, static_cast<int>(w_), static_cast<int>(h_) };
    op.bounds = rect_and(op.kind == PaintOp::kText ? op.bounds : op.r, canvas);
    if (op.bounds.w <= 0 || op.bounds.h <= 0) return;   // off the canvas: it draws nothing
    if (op.kind != PaintOp::kClear && op.kind != PaintOp::kClearTo) {
        // A page in layers: what this op covers joins the page's current group, at this canvas's depth (groups()).
        UiCanvas* owner = layer_parent_ ? layer_parent_ : this;
        if (owner->layered()) {
            int depth = 2;
            for (int d = 0; d < 4; ++d) if (owner->layers_[static_cast<size_t>(d)] == this) depth = d;
            owner->note_group(depth, op.bounds);
        }
    }
    uint64_t h = hash_mix(op.hash, (static_cast<uint64_t>(op.kind) << 16) | (static_cast<uint64_t>(op.flags) << 8) | op.alpha);
    h = hash_mix(h, (static_cast<uint64_t>(static_cast<uint32_t>(op.r.x)) << 32) | static_cast<uint32_t>(op.r.y));
    h = hash_mix(h, (static_cast<uint64_t>(static_cast<uint32_t>(op.r.w)) << 32) | static_cast<uint32_t>(op.r.h));
    uint64_t cols = 0;
    std::memcpy(&cols, &op.c, 4);
    std::memcpy(reinterpret_cast<uint8_t*>(&cols) + 4, &op.c2, 4);
    h = hash_mix(h, cols);
    h = hash_mix(h, (static_cast<uint64_t>(static_cast<uint32_t>(op.i0)) << 32) | static_cast<uint32_t>(op.i1));
    h = hash_bytes(reinterpret_cast<const uint8_t*>(op.f), sizeof(op.f), h);
    switch (op.kind) {
        case PaintOp::kText:
        case PaintOp::kTextMask: {
            const std::string& t = rec_->strings[static_cast<size_t>(op.ref)];
            h = hash_bytes(reinterpret_cast<const uint8_t*>(t.data()), t.size(), h);
            break;
        }
        case PaintOp::kImage:
        case PaintOp::kImageTinted:   // an image in a cache is never changed: which one it is says what it holds
            h = hash_mix(h, reinterpret_cast<uintptr_t>(rec_->images[static_cast<size_t>(op.ref)]));
            break;
        case PaintOp::kClearTo:
            h = hash_mix(h, reinterpret_cast<uintptr_t>(rec_->buffers[static_cast<size_t>(op.ref)].get()));
            break;
        default: break;   // a mask's own hash came in with op.hash
    }
    op.hash = h;
    rec_->ops.push_back(op);
}

namespace {

// The rectangles where two pages differ: the bounds of every op that is in one list and not, in its place, in the other.
// Ops are matched in order by their hash; at a mismatch the nearer way back into step is taken (some ops dropped, or some
// added). Unmatched ops cover every pixel that can differ: pixels outside their bounds are drawn by the same ops in the
// same order in both lists.
void diff_lists(const PaintList& a, const PaintList& b, std::vector<Rect>& out) {
    const size_t n = a.ops.size(), m = b.ops.size();
    size_t i = 0, j = 0;
    auto same = [&](size_t x, size_t y) { return a.ops[x].hash == b.ops[y].hash && a.ops[x].kind == b.ops[y].kind; };
    while (i < n && j < m && same(i, j)) { ++i; ++j; }   // the common start: most of a page when a hover moved
    if (i == n && j == m) return;
    // An op found nowhere in the other list is on its own: dropped, or new. (Sorted hashes: a new page is told from the
    // one before in one pass, without looking ahead from every op.)
    std::vector<uint64_t> in_a, in_b;
    in_a.reserve(n - i);
    in_b.reserve(m - j);
    for (size_t k = i; k < n; ++k) in_a.push_back(a.ops[k].hash);
    for (size_t k = j; k < m; ++k) in_b.push_back(b.ops[k].hash);
    std::sort(in_a.begin(), in_a.end());
    std::sort(in_b.begin(), in_b.end());
    auto has = [](const std::vector<uint64_t>& v, uint64_t h) { return std::binary_search(v.begin(), v.end(), h); };
    constexpr size_t kLook = 256;
    while (i < n && j < m) {
        if (same(i, j)) { ++i; ++j; continue; }
        if (!has(in_b, a.ops[i].hash)) { out.push_back(a.ops[i].bounds); ++i; continue; }
        if (!has(in_a, b.ops[j].hash)) { out.push_back(b.ops[j].bounds); ++j; continue; }
        // Both are somewhere in the other list: the nearer way back into step (two ops in a row matching, or a list's end).
        size_t skip_a = 0, skip_b = 0;
        for (size_t d = 1; d <= kLook; ++d) {
            if (i + d < n && same(i + d, j) && (i + d + 1 >= n || j + 1 >= m || same(i + d + 1, j + 1))) { skip_a = d; break; }
            if (j + d < m && same(i, j + d) && (i + 1 >= n || j + d + 1 >= m || same(i + 1, j + d + 1))) { skip_b = d; break; }
        }
        if (skip_a) { for (size_t k = 0; k < skip_a; ++k) out.push_back(a.ops[i + k].bounds); i += skip_a; }
        else if (skip_b) { for (size_t k = 0; k < skip_b; ++k) out.push_back(b.ops[j + k].bounds); j += skip_b; }
        else { out.push_back(a.ops[i].bounds); out.push_back(b.ops[j].bounds); ++i; ++j; }
    }
    for (; i < n; ++i) out.push_back(a.ops[i].bounds);
    for (; j < m; ++j) out.push_back(b.ops[j].bounds);
}

bool same_button(const UiButton& a, const UiButton& b) {
    return a.id == b.id && a.enabled == b.enabled && a.rect.x == b.rect.x && a.rect.y == b.rect.y && a.rect.w == b.rect.w && a.rect.h == b.rect.h;
}

} // namespace

// Rectangles that overlap, or nearly touch, become one; more than a handful become their bounding box.
void merge_paint_rects(std::vector<Rect>& rects) {
    rects.erase(std::remove_if(rects.begin(), rects.end(), [](const Rect& r) { return r.w <= 0 || r.h <= 0; }), rects.end());
    constexpr int kNear = 12;
    bool merged = true;
    while (merged) {
        merged = false;
        for (size_t a = 0; a < rects.size() && !merged; ++a) {
            for (size_t b = a + 1; b < rects.size(); ++b) {
                const Rect grown{ rects[a].x - kNear, rects[a].y - kNear, rects[a].w + 2 * kNear, rects[a].h + 2 * kNear };
                if (rect_and(grown, rects[b]).w > 0) {
                    rects[a] = rect_or(rects[a], rects[b]);
                    rects.erase(rects.begin() + static_cast<long>(b));
                    merged = true;
                    break;
                }
            }
        }
    }
    if (rects.size() > 6) {
        Rect all{};
        for (const auto& r : rects) all = rect_or(all, r);
        rects.assign(1, all);
    }
}

// The page built since its clear goes to the painter: only where it differs from the page before.
void UiCanvas::commit_list() {
    if (!rec_ || !painter_ || !tex_mgr_ || tex_id_ == render::kInvalidTexture) return;
    std::shared_ptr<const PaintList> list = std::move(rec_);
    rec_.reset();
    const Rect canvas{ 0, 0, static_cast<int>(w_), static_cast<int>(h_) };
    std::vector<Rect> rects;
    if (!last_ || last_->w != list->w || last_->h != list->h) rects.push_back(canvas);
    else diff_lists(*last_, *list, rects);
    merge_paint_rects(rects);
    long long area = 0;
    for (const auto& r : rects) area += static_cast<long long>(r.w) * r.h;
    if (area * 10 >= static_cast<long long>(w_) * h_ * 7) rects.assign(1, canvas);   // most of the page: the page

    // The next page's masks are looked up among this one's.
    kept_masks_.swap(rec_masks_);
    rec_masks_.clear();

    // (A page's layer is built inside its press layer's build: the time is counted there, once.)
    const float rec_ms = layer_parent_ ? 0.0f : ms_between(record_t0_, std::chrono::steady_clock::now());
    ++stats_.records;
    stats_.record_ms += rec_ms;
    stats_.record_ms_max = std::max(stats_.record_ms_max, rec_ms);

    last_ = list;
    // Nothing on it but its clear to nothing: once that is in the texture the canvas needn't be drawn (blank()).
    pending_blank_ = list->ops.empty() || (list->ops.size() == 1 && list->ops[0].kind == PaintOp::kClear && list->ops[0].c.a == 0);
    if (rects.empty()) {
        // The same pixels (a hover that is not on this page, a rebuild that changed nothing).
        settle_buttons();
        return;
    }
    ++submitted_seq_;
    marks_.push_back({ submitted_seq_, pump_count_, rects.size() == 1 && rects[0].w == canvas.w && rects[0].h == canvas.h });
    settle_buttons();
    ++stats_.jobs;
    painter_->submit(std::static_pointer_cast<PagePainter::Mailbox>(mailbox_), submitted_seq_, std::move(list), std::move(rects));
}

// What the painter finished goes into the canvas's pixels and, as rectangles, into its texture.
bool UiCanvas::results_in() const {
    if (!mailbox_) return false;
    auto* box = static_cast<PagePainter::Mailbox*>(mailbox_.get());
    std::lock_guard<std::mutex> lock(box->m);
    return !box->done.empty() && box->done.back().seq >= submitted_seq_;
}

void UiCanvas::pump() {
    if (layer_parent_) return;   // a layer of a page: its press layer takes it in with the rest of the page
    if (layered()) {
        // A page's layers go into their textures in the same frame: a hover or a new page never shows one layer of the
        // new picture over another of the old. A paint that is in waits for the page's others (a few frames at most:
        // after 8 it stops waiting, so a page rebuilt every frame can't hold its own picture back for good).
        bool all_in = !(own_pending() && !results_in());
        for (const UiCanvas* l : layers_) if (l && l->own_pending() && !l->results_in()) all_in = false;
        if (!all_in && held_pumps_ < 8) {
            ++held_pumps_;
            ++pump_count_;
            for (UiCanvas* l : layers_) if (l) ++l->pump_count_;
            return;
        }
        held_pumps_ = 0;
        for (UiCanvas* l : layers_) if (l) l->pump_own();
    }
    pump_own();
    if (!paint_pending()) {
        hidden_ = false;
        settle_buttons();
    }
}

void UiCanvas::pump_own() {
    ++pump_count_;
    if (!painter_ || !mailbox_ || submitted_seq_ == applied_seq_) return;
    auto* box = static_cast<PagePainter::Mailbox*>(mailbox_.get());
    std::deque<PagePainter::Result> done;
    {
        std::lock_guard<std::mutex> lock(box->m);
        done.swap(box->done);
    }
    static const bool paint_log = std::getenv("WARLOK_PAINT_LOG") != nullptr;
    for (auto& res : done) {
        const auto t0 = std::chrono::steady_clock::now();
        long long px = 0;
        for (auto& piece : res.pieces) {
            const Rect& r = piece.rect;
            if (r.w <= 0 || r.h <= 0 || piece.pixels.size() != static_cast<size_t>(r.w) * r.h * 4) continue;
            px += static_cast<long long>(r.w) * r.h;
            const bool whole = r.x == 0 && r.y == 0 && r.w == static_cast<int>(w_) && r.h == static_cast<int>(h_);
            tex_mgr_->update_dynamic_rgba8_rect(tex_id_, piece.pixels.data(), static_cast<uint32_t>(r.x), static_cast<uint32_t>(r.y),
                                                static_cast<uint32_t>(r.w), static_cast<uint32_t>(r.h));
            if (whole) {
                pixels_.swap(piece.pixels);
                ++stats_.whole;
            } else {
                for (int y = 0; y < r.h; ++y) {
                    std::memcpy(&pixels_[(static_cast<size_t>(r.y + y) * w_ + static_cast<size_t>(r.x)) * 4],
                                &piece.pixels[static_cast<size_t>(y) * r.w * 4], static_cast<size_t>(r.w) * 4);
                }
                ++stats_.rects;
            }
        }
        applied_seq_ = res.seq;
        shown_blank_ = applied_seq_ == submitted_seq_ && pending_blank_;
        // How long the oldest commit this answers was out, in frames.
        bool any_whole = false;
        uint64_t oldest = pump_count_;
        while (!marks_.empty() && marks_.front().seq <= res.seq) {
            oldest = std::min(oldest, marks_.front().pump);
            any_whole = any_whole || marks_.front().whole;
            marks_.pop_front();
        }
        const int frames = static_cast<int>(pump_count_ - oldest);
        if (any_whole) {
            ++stats_.whole_n;
            stats_.whole_frames_sum += frames;
            stats_.whole_frames_max = std::max(stats_.whole_frames_max, frames);
        } else {
            ++stats_.part_n;
            if (frames <= 1) ++stats_.part_next;
            stats_.part_frames_max = std::max(stats_.part_frames_max, frames);
        }
        const float apply_ms = ms_between(t0, std::chrono::steady_clock::now());
        stats_.px += px;
        stats_.worker_ms += res.worker_ms;
        stats_.worker_ms_max = std::max(stats_.worker_ms_max, res.worker_ms);
        stats_.apply_ms += apply_ms;
        stats_.apply_ms_max = std::max(stats_.apply_ms_max, apply_ms);
        if (!res.whole.empty() && res.whole.size() == pixels_.size()) {
            // WARLOK_PAINT_VERIFY: the list drawn whole, in one go, against the canvas as its rectangles left it.
            long long bad = 0;
            for (size_t k = 0; k + 4 <= pixels_.size(); k += 4) bad += std::memcmp(&pixels_[k], &res.whole[k], 4) != 0;
            stats_.verify_bad += bad;
            if (bad) WARLOK_LOG_WARN("WARLOK_PAINT verify %s: %lld pixels differ from the page painted whole", name_.c_str(), bad);
        }
        if (paint_log) {
            WARLOK_LOG_INFO("WARLOK_PAINT worker %s: %zu rect(s), %lld px of %u, painted in %.2f ms off the frame thread, taken in %.2f ms on it",
                            name_.c_str(), res.pieces.size(), px, w_ * h_, res.worker_ms, apply_ms);
        }
    }
}

// Which buttons take a press now. With every paint in, the page built is the page drawn: all of them. With one on its
// way, the buttons on screen now (where they are drawn: a button may sit elsewhere on the page that is coming) that the
// coming page still offers, enabled as they are shown.
void UiCanvas::settle_buttons() {
    if (!paint_pending()) {
        shown_buttons_ = buttons_;
        live_buttons_.clear();
        buttons_changed_ = false;
        return;
    }
    live_buttons_.clear();
    for (const auto& s : shown_buttons_) {   // in the order they were drawn: the top-most still wins a press
        for (const auto& b : buttons_) {
            if (b.id == s.id && b.enabled == s.enabled) { live_buttons_.push_back(s); break; }
        }
    }
    bool same = shown_buttons_.size() == buttons_.size();
    for (size_t i = 0; same && i < buttons_.size(); ++i) same = same_button(shown_buttons_[i], buttons_[i]);
    buttons_changed_ = !same;
}

void UiCanvas::hide_until_painted() {
    if (!paint_pending()) return;
    hidden_ = true;
    shown_buttons_.clear();   // nothing of it is on screen: nothing of it takes a press
    settle_buttons();
}

void UiCanvas::finish_paint() {
    if (layer_parent_ || !paint_pending()) return;   // (a layer is finished by its page's press layer)
    for (UiCanvas* l : layers_) {
        if (l && l->painter_ && l->mailbox_ && l->own_pending()) l->painter_->wait_for(*static_cast<PagePainter::Mailbox*>(l->mailbox_.get()), l->submitted_seq_);
    }
    if (painter_ && mailbox_ && own_pending()) painter_->wait_for(*static_cast<PagePainter::Mailbox*>(mailbox_.get()), submitted_seq_);
    pump();
}

// The pixels a canvas of the list's size has in `clip` after the whole list: each op drawn by the canvas's own code on a
// canvas the size of the clip, moved by the clip's corner (every op places its pixels relative to its own rectangle, so
// moving it by whole pixels moves its pixels and changes none).
void UiCanvas::replay(const PaintList& list, Rect clip, FontBank& fonts, std::vector<uint8_t>& out) {
    UiCanvas tmp;
    tmp.init(nullptr, &fonts, static_cast<uint32_t>(std::max(0, clip.w)), static_cast<uint32_t>(std::max(0, clip.h)));
    for (const PaintOp& op : list.ops) {
        if (rect_and(op.bounds, clip).w <= 0) continue;
        const Rect r{ op.r.x - clip.x, op.r.y - clip.y, op.r.w, op.r.h };
        switch (op.kind) {
            case PaintOp::kClear: tmp.clear(op.c); break;
            case PaintOp::kClearTo: {
                const std::vector<uint8_t>& src = *list.buffers[static_cast<size_t>(op.ref)];
                if (src.size() != static_cast<size_t>(list.w) * list.h * 4) break;
                const int x0 = std::max(0, clip.x), y0 = std::max(0, clip.y);
                const int x1 = std::min(static_cast<int>(list.w), clip.x + clip.w), y1 = std::min(static_cast<int>(list.h), clip.y + clip.h);
                for (int y = y0; y < y1 && x1 > x0; ++y) {
                    std::memcpy(&tmp.pixels_[(static_cast<size_t>(y - clip.y) * clip.w + static_cast<size_t>(x0 - clip.x)) * 4],
                                &src[(static_cast<size_t>(y) * list.w + static_cast<size_t>(x0)) * 4], static_cast<size_t>(x1 - x0) * 4);
                }
                break;
            }
            case PaintOp::kFillRect: tmp.fill_rect(r, op.c); break;
            case PaintOp::kGradV: tmp.fill_gradient_v(r, op.c, op.c2); break;
            case PaintOp::kRoundRect: tmp.fill_rounded_rect(r, op.i0, op.c); break;
            case PaintOp::kStrokeRound: tmp.stroke_rounded_rect(r, op.i0, op.i1, op.c); break;
            case PaintOp::kImage: tmp.draw_image(r, list.images[static_cast<size_t>(op.ref)], (op.flags & 1) != 0, op.alpha); break;
            case PaintOp::kImageTinted:
                tmp.draw_image_tinted(r, list.images[static_cast<size_t>(op.ref)], op.f[0], op.f[1], op.f[2], op.alpha, (op.flags & 1) != 0);
                break;
            case PaintOp::kMask: tmp.draw_text_mask(*list.masks[static_cast<size_t>(op.ref)], r.x, r.y, op.c); break;
            case PaintOp::kText:
                tmp.draw_text(static_cast<FontRole>(op.i0), op.i1, list.strings[static_cast<size_t>(op.ref)], r.x, r.y, op.r.w,
                              static_cast<Align>((op.flags >> 1) & 3), op.c, (op.flags & 1) != 0);
                break;
            case PaintOp::kTextMask:
                tmp.draw_text_mask(fonts.render_text_mask(static_cast<FontRole>(op.i0), op.i1, list.strings[static_cast<size_t>(op.ref)], op.f[0],
                                                          static_cast<int>(op.f[1])), r.x, r.y, op.c);
                break;
            case PaintOp::kSlash:
                tmp.fill_slash(op.f[0] - static_cast<float>(clip.x), op.f[1] - static_cast<float>(clip.y), op.f[2], op.f[3], op.c, op.f[4]);
                break;
        }
    }
    out = std::move(tmp.pixels_);
}

} // namespace warlok::ui
