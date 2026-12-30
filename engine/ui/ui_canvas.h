#pragma once

#include "render/texture.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace warlok::ui {

class PagePainter;

enum class FontRole {
    Display, // BodoniModa_72pt-Regular / PlayfairDisplay
    Title,   // BebasNeue-Regular
    Body,    // Poppins-SemiBold
    Mono,    // SpaceMono-Bold
    Pixel,   // Silkscreen-Regular
    // WarlokDS's card fonts (WarlokDS.cpp:121-137), 2026-12-04:
    SerifMed,   // BodoniModa_72pt-Medium
    Serif,      // BodoniModa_28pt-Regular
    PoppinsMed, // Poppins-Medium
    Drama,      // PlayfairDisplay-BlackItalic (WarlokDS EFont::Drama: names, VS)
};

// A line of text as coverage (0..255), for painters that place, scale or turn it (the W1 card's indices).
struct TextMask {
    int w = 0, h = 0;      // line box incl. the outline
    int ascent = 0;        // baseline from the top
    std::vector<uint8_t> a;
};

enum class Align { Left, Center, Right };

struct Color {
    uint8_t r = 255, g = 255, b = 255, a = 255;
    static constexpr Color rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) { return {r, g, b, a}; }
    static constexpr Color hex(uint32_t rgb, uint8_t a = 255) {
        return { static_cast<uint8_t>((rgb >> 16) & 0xFF),
                 static_cast<uint8_t>((rgb >> 8) & 0xFF),
                 static_cast<uint8_t>(rgb & 0xFF), a };
    }
};

// Warlok Gothic Casino Theme Tokens (matching WarlokTheme.h / DESIGN_SYSTEM.md)
namespace theme {
inline constexpr Color kObsidian      = Color::hex(0x111015, 246);
inline constexpr Color kPanelBg       = Color::hex(0x17141C, 242);
inline constexpr Color kPanelElevated = Color::hex(0x221D29, 246);
inline constexpr Color kFeltGreen     = Color::hex(0x153B2B, 255);
inline constexpr Color kCrimson       = Color::hex(0x9E202B, 255);
inline constexpr Color kCrimsonBright = Color::hex(0xC9323E, 255);
inline constexpr Color kGold          = Color::hex(0xD9B36C, 255);
inline constexpr Color kGoldBright    = Color::hex(0xF5D993, 255);
inline constexpr Color kGoldDim       = Color::hex(0x8C6E3B, 255);
inline constexpr Color kIvory         = Color::hex(0xF4ECE0, 255);
inline constexpr Color kParchment     = Color::hex(0xEAE0CD, 255);
inline constexpr Color kMutedText     = Color::hex(0xABA194, 255);
inline constexpr Color kTealAccent    = Color::hex(0x36A89E, 255);
inline constexpr Color kVfdAmber      = Color::hex(0xFFB338, 255);
inline constexpr Color kDangerRed     = Color::hex(0xE04048, 255);
inline constexpr Color kSuccessGreen  = Color::hex(0x3CBF7A, 255);
} // namespace theme

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool contains(int px, int py) const {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
};

struct UiButton {
    std::string id;
    std::string label;
    Rect rect;
    bool enabled = true;
};

struct CpuImage {
    int w = 0;
    int h = 0;
    std::vector<uint8_t> rgba;
};

// FreeType font library + automatic Symbols2 & CJK fallback bank.
class FontBank {
public:
    FontBank() = default;
    ~FontBank();

    // share_bytes_with: another bank whose font files this one uses instead of reading them again (17 MB of them is one
    // CJK face). Each bank still has its own FreeType library and faces, so each still belongs to one thread.
    bool init(const FontBank* share_bytes_with = nullptr);
    void shutdown();

    // Load cached CPU PNG/JPG image (for card art, Warlok DS decals, icons).
    const CpuImage* load_cpu_image(const std::string& asset_rel_path);

    // An image read and decoded off the frame thread (docs/XR_PORT_AUDIT.md E8). A bank belongs to one thread: its
    // FreeType faces and its caches are not shared (the asset loader's worker has a bank of its own). decode_cpu_image is
    // load_cpu_image's read and decode with no bank at all, for any thread; adopt_cpu_image keeps such an image in this
    // bank as if load_cpu_image had read it (an empty one: "looked for, not there"), on the bank's own thread.
    static bool decode_cpu_image(const std::string& asset_rel_path, CpuImage& out);
    void adopt_cpu_image(const std::string& asset_rel_path, CpuImage&& img);
    bool has_cpu_image(const std::string& asset_rel_path) const { return img_cache_.find(asset_rel_path) != img_cache_.end(); }
    // Gives an image this bank has read to another bank (out is empty when it was looked for and not there). A card's own
    // art is read by the worker's bank to paint the face, then handed to the frame thread's, which has always kept it.
    bool take_cpu_image(const std::string& asset_rel_path, CpuImage& out) {
        auto it = img_cache_.find(asset_rel_path);
        if (it == img_cache_.end()) return false;
        out = std::move(it->second);
        img_cache_.erase(it);
        return true;
    }
    // load_cpu_image on an image that is not in yet asks the hook first (the asset loader commits a finished request, waits
    // for one being decoded, or drops a queued one and returns false). With late logging on, a file it then reads and
    // decodes on the calling thread is logged as "WARLOK_LOAD late: image <path> <ms>".
    void set_miss_hook(std::function<bool(const std::string& asset_rel_path)> hook) { miss_hook_ = std::move(hook); }
    void set_late_log(bool on) { late_log_ = on; }

    // Rasterize UTF-8 string into an RGBA8 canvas buffer.
    void draw_text(uint8_t* dst_rgba, int dst_w, int dst_h,
                   FontRole role, int px_size, const std::string& utf8,
                   int x, int y, int max_w, Align align, Color color, bool shadow = true);

    int measure_text_width(FontRole role, int px_size, const std::string& utf8);

    // Slate-style text (WarlokDS InkFont): letter spacing in px after each glyph, an outline of N px in the same
    // colour; the box is the font's line height (ascender - descender) with the baseline at the ascender.
    float measure_text_ex(FontRole role, int px_size, const std::string& utf8, float tracking_px);
    TextMask render_text_mask(FontRole role, int px_size, const std::string& utf8, float tracking_px, int outline_px);
    // The line box render_text_mask gives the same words (w, h, ascent), with no coverage: nothing is rasterised.
    TextMask text_mask_size(FontRole role, int px_size, const std::string& utf8, float tracking_px, int outline_px);

    // A glyph's advance is the same in every bank (the same font file at the same size), and FreeType takes some 10 us to
    // work one out the first time: a page built for the first time measured hundreds of them on the frame thread. They are
    // kept in one table every bank reads and adds to, and a worker's bank fills it ahead of the pages: warm_advances works
    // out one font's Latin letters at one size (call it for the sizes pages use, on the bank's own thread).
    void warm_advances(FontRole role, int px_size);

private:
    struct FaceSlot {
        std::shared_ptr<const std::vector<uint8_t>> bytes;   // the font file; shared between banks, never changed
        void* ft_face = nullptr; // FT_Face
    };

    void* find_face_for_codepoint(FontRole role, uint32_t cp);
    void* find_face_uncached(FontRole role, uint32_t cp);

    // Rasterised glyphs and advances, kept by face, pixel size and character (FontBank::glyph).
    struct Glyph {
        bool ok = false;
        int w = 0, rows = 0, left = 0, top = 0;
        long advance = 0;            // 26.6, from the rendering load
        std::vector<uint8_t> cov;    // w * rows coverage
    };
    struct GlyphKey {
        void* face; uint32_t px; uint32_t cp;
        bool operator==(const GlyphKey& o) const { return face == o.face && px == o.px && cp == o.cp; }
    };
    struct GlyphKeyHash {
        size_t operator()(const GlyphKey& k) const {
            return std::hash<void*>()(k.face) ^ (static_cast<size_t>(k.px) * 0x9E3779B97F4A7C15ull) ^ (static_cast<size_t>(k.cp) * 0xC2B2AE3D27D4EB4Full);
        }
    };
    const Glyph* glyph(void* face, int px, uint32_t cp);
    bool glyph_advance(void* face, int px, uint32_t cp, long& out_26_6);
    std::unordered_map<GlyphKey, Glyph, GlyphKeyHash> glyphs_;
    std::unordered_map<GlyphKey, std::pair<bool, long>, GlyphKeyHash> advances_;
    std::unordered_map<uint64_t, void*> face_for_;

    void* ft_lib_ = nullptr; // FT_Library
    FaceSlot faces_[11]{};   // 0..8 FontRole + 9 Symbols2 + 10 NotoSansSC
    std::unordered_map<std::string, CpuImage> img_cache_;
    std::function<bool(const std::string&)> miss_hook_;
    bool late_log_ = false;
    // render_text_mask's results, kept: a page asked again for the same words (every time its hovered button changes) gets
    // them without rasterising them again. Emptied when it holds more than a few MB.
    std::unordered_map<std::string, TextMask> mask_cache_;
    size_t mask_cache_bytes_ = 0;
};

// ---- A page as a list of what was drawn on it (docs/XR_PORT_AUDIT.md E5) -----------------------------------------------
// A canvas given a PagePainter does not rasterise when its page is built: each drawing call is kept as an op, with what it
// needs to be drawn later (its words, its mask, a pointer to its image). commit() compares the new list with the one
// before, works out the rectangles where they differ, and has the painter's thread draw only those from the whole list;
// the frame thread then uploads those rectangles. A hovered button is its own rectangle (a millisecond off the frame
// thread, not a 30 ms repaint on it), and a new page is the whole canvas, painted without holding a frame.
struct PaintOp {
    enum Kind : uint8_t { kClear, kClearTo, kFillRect, kGradV, kRoundRect, kStrokeRound, kImage, kImageTinted, kMask, kText, kSlash,
                          kTextMask };
    Kind kind = kFillRect;
    uint8_t flags = 0;        // image: cover; text: bit 0 shadow, bits 1-2 its Align
    uint8_t alpha = 255;
    Rect r{};                 // the op's own rectangle (text and mask: x, y; text: max_w in w)
    Rect bounds{};            // every pixel the op can touch, clipped to the canvas (text: generously)
    Color c{}, c2{};
    int i0 = 0, i1 = 0;       // a radius and a thickness; a text's font role and px size
    float f[5]{};             // an image's tint; a slash's x, y, w, h, degrees; a tracked text's tracking and outline
    int ref = -1;             // which of the list's strings / masks / images / buffers
    uint64_t hash = 0;        // of all of the above and of what ref names: equal ops draw the same pixels
};
struct PaintList {
    uint32_t w = 0, h = 0;
    std::vector<PaintOp> ops;
    std::vector<std::string> strings;
    std::vector<std::shared_ptr<const TextMask>> masks;
    std::vector<const CpuImage*> images;    // in a FontBank's or the card faces' cache: kept for the session, never changed
    std::vector<std::shared_ptr<const std::vector<uint8_t>>> buffers;
};
void merge_paint_rects(std::vector<Rect>& rects);   // overlapping or nearly touching rectangles as one (ui_canvas.cpp)

// Retained dirty-flagged world-space UI surface (0 GPU work when clean, 1 draw call when displayed).
class UiCanvas {
public:
    // With no texture manager the canvas is CPU only: it paints into its pixels, has no texture (texture_id() is
    // kInvalidTexture) and commit() does nothing. A card face painted on a worker thread uses it that way; the frame
    // thread makes the texture from take_image().
    bool init(render::TextureManager* tex_mgr, FontBank* fonts, uint32_t width, uint32_t height);
    void clear(Color c = Color::rgba(0, 0, 0, 0));
    void clear_to(const std::vector<uint8_t>& px);   // start a repaint from kept pixels of this canvas's size
    void clear_to(std::shared_ptr<const std::vector<uint8_t>> px);   // the same, kept by the page's list without a copy
    const std::vector<uint8_t>& pixel_data() const { return pixels_; }

    // ---- Painted off the frame thread ----
    // With a painter the canvas keeps a page as a list (PaintList) and commit() hands its changed rectangles to the
    // painter's thread; pump() takes what that thread finished and uploads it. Without one (the default) every call
    // draws at once and commit() uploads the canvas, as before.
    void set_painter(PagePainter* painter, const char* name);
    bool deferred() const { return painter_ != nullptr; }
    void pump();                        // frame thread, once a frame: what the painter finished goes into the texture
    bool paint_pending() const {        // of this canvas or, for a page in layers, of any of its layers
        if (own_pending()) return true;
        for (const UiCanvas* l : layers_) if (l && l->own_pending()) return true;
        return false;
    }

    // ---- A page in layers (the lid's layered glass: LidScreenWidget.h:384-388, BriefcaseMenu.cpp:393-443) ----
    // This canvas is the page's press layer (depth 2) and owns its buttons; the glass (0), the words (1) and what floats
    // nearest (3) are canvases of the same size, each drawn as its own quad at its depth. set_layer(d) sends the drawing
    // calls that follow to that depth's canvas (2, or a depth with no canvas: this one); buttons and hit regions always
    // stay here. A clear of this canvas clears the others too (a page starts on all of them), and commit, pump,
    // paint_pending, hide_until_painted, hidden and finish_paint cover them: a page's layers go into their textures in
    // the same frame, and a press is live only once all of them are in. With no targets set, set_layer does nothing.
    void set_layer_targets(UiCanvas* glass, UiCanvas* words, UiCanvas* floating);
    void set_layer(int depth) { route_ = depth >= 0 && depth < 4 ? layers_[static_cast<size_t>(depth)] : nullptr; group_break_ = true; }
    // A page in layers is built in groups (ULidScreenWidget::Group, LidScreenWidget.cpp:1133-1141): parts of the page that
    // type in on their own, one after another in the order built, whatever their depth. Here a group is a run of drawing
    // between two set_layer() calls or hit regions (a button's own drawing, a block of words), with its depth and the
    // rectangle its pixels cover. The glass (depth 0) is no group: it is always there. Tracked while the page is recorded
    // for the painter; empty without one.
    struct Group { int depth = 2; Rect rect{}; };
    const std::vector<Group>& groups() const { return groups_; }
    bool layered() const { return layers_[0] || layers_[1] || layers_[3]; }
    // True while the texture holds nothing at all (a page's layer with nothing on it): its quad needn't be drawn.
    bool blank() const { return shown_blank_; }
    void finish_paint();                // waits for every paint asked for and takes it (the hand sim's presses, a capture)
    // A canvas that comes on show with a paint pending shows nothing until that paint is in (texture_id() is a transparent
    // texture meanwhile): never the page it last showed. No effect when nothing is pending.
    void hide_until_painted();
    bool hidden() const { return hidden_; }
    // A band (x, y, w, h) turned `deg` about its centre (WarlokDS FCanvas::Slash), as one op.
    void fill_slash(float x, float y, float w, float h, Color c, float deg);
    // Draws ops[...] of `list` into `out` (clip.w x clip.h RGBA8, starting clear): the pixels a canvas of the list's size
    // would have in `clip` after the whole list. Any thread, with that thread's own FontBank.
    static void replay(const PaintList& list, Rect clip, FontBank& fonts, std::vector<uint8_t>& out);
    struct PaintStats { int records = 0, jobs = 0, whole = 0, rects = 0; double record_ms = 0, worker_ms = 0, apply_ms = 0;
                        float record_ms_max = 0, worker_ms_max = 0, apply_ms_max = 0; long long px = 0; long long verify_bad = 0;
                        // Frames from a page being built to its pixels being in the texture (1: the next frame), for a
                        // change of part of a page (a hover) and for a whole page.
                        int part_n = 0, part_next = 0, part_frames_max = 0, whole_n = 0, whole_frames_max = 0; long long whole_frames_sum = 0; };
    const PaintStats& paint_stats() const { return stats_; }
    // A canvas with no painter draws where it is called. Under WARLOK_PAINT_LOG the time from its clear to its commit is
    // counted: in its own paint_stats() (records, record_ms) and, for every such canvas together, here (frame thread).
    struct DirectTotals { int n = 0; double ms = 0; float ms_max = 0; };
    static DirectTotals direct_totals();
    const char* name() const { return name_.c_str(); }

    void fill_rect(Rect r, Color c);
    void fill_rounded_rect(Rect r, int radius, Color c);
    void stroke_rounded_rect(Rect r, int radius, int thickness, Color c);
    void fill_gradient_v(Rect r, Color top, Color bottom);
    void draw_image(Rect r, const CpuImage* img, bool cover = true, uint8_t alpha = 255);
    void draw_text(FontRole role, int px_size, const std::string& utf8,
                   int x, int y, int max_w, Align align, Color c, bool shadow = true);
    void draw_text_wrapped(FontRole role, int px_size, const std::string& utf8,
                           Rect box, Color c, int line_gap = 6, bool shadow = true);

    // Glowing 7-segment casino VFD readout (matches SWarlokVFD)
    void draw_vfd(Rect r, const std::string& digits, Color glow_col = theme::kVfdAmber);

    // Draws & registers an interactive button hit rect for ray + direct finger poke
    void button(const std::string& id, Rect r, const std::string& label,
                bool hovered = false, bool primary = false, bool enabled = true,
                const std::string& sublabel = {});

    // The case's lid screen (2026-12-04, Unreal's ULidScreenWidget): a square outline, art multiplied by a tint (the
    // phosphor green), a press region with nothing drawn, and the lid's button look for pages not yet ported.
    void frame(Rect r, int thickness, Color c);
    void draw_image_tinted(Rect r, const CpuImage* img, float tr, float tg, float tb, uint8_t alpha = 255, bool cover = true);
    void hit_region(const std::string& id, Rect r, bool enabled = true);
    // Plaque: Unreal's UWarlokDSButton on the run's tablet pages (WarlokDS.cpp ButtonBrush, WarlokDSWidgets.cpp:283-394): a
    // rounded plaque on the button's rect (lacquer, or crimson for the call to action) with a brass rim, gold when hovered,
    // the label in Poppins capitals at button_px * 1.08, a gold diamond at the left of a hovered plain one.
    enum class ButtonStyle { Casino, Phosphor, Plaque };
    void set_button_px(int px) { button_px_ = px; }
    void set_button_style(ButtonStyle s) { style_ = s; }
    ButtonStyle button_style() const { return style_; }

    // Uploads CPU pixels to Vulkan texture ONLY when dirty_ is true.
    void commit();

    // Hit-test UV in [0..1]x[0..1] against registered buttons. With a painter, while a new page is on its way to the
    // texture, the buttons are the ones drawn on screen, where they are drawn, that the new page still offers (same id,
    // enabled the same): a press acts on a button that is on screen and still means the same, or on nothing. buttons()
    // is that same list: what a player can see and press this frame.
    std::string hit_test(float u, float v) const;
    const std::vector<UiButton>& buttons() const { return buttons_stale() ? live_buttons_ : buttons_; }

    render::TextureId texture_id() const { return (layer_parent_ ? layer_parent_->hidden_ : hidden_) ? clear_tex_ : tex_id_; }
    uint32_t width() const { return w_; }
    uint32_t height() const { return h_; }
    bool dirty() const { return dirty_; }
    // The CPU pixels as an image another canvas can draw (a card face on the lid).
    CpuImage snapshot() const { return CpuImage{ static_cast<int>(w_), static_cast<int>(h_), pixels_ }; }
    // The same without a copy: the canvas gives its pixels away and is empty afterwards.
    CpuImage take_image() { CpuImage im{ static_cast<int>(w_), static_cast<int>(h_), std::move(pixels_) }; pixels_.clear(); w_ = h_ = 0; return im; }
    // A text mask (FontBank::render_text_mask) with its top-left at (x, y), in colour c.
    void draw_text_mask(const TextMask& m, int x, int y, Color c);
    // The same pixels as draw_text_mask(render_text_mask(role, px, words, tracking, outline), x, y, c). With a painter the
    // mask is made on the painter's thread: the frame thread only measures (FontBank::text_mask_size), where rasterising
    // a line of large letters for the first time took it several milliseconds.
    void draw_text_tracked(FontRole role, int px_size, const std::string& utf8, float tracking_px, int outline_px, int x, int y, Color c);
    // Direct pixel access for painters that compose their own layers (the W1 card face).
    uint8_t* pixels() { dirty_ = true; return pixels_.data(); }
    void mark_dirty() { dirty_ = true; }

private:
    void blend_pixel(int x, int y, Color c);
    bool recording() const { return painter_ != nullptr; }
    void record(PaintOp op);
    void begin_list();
    void record_open();
    void commit_list();
    bool buttons_stale() const { return painter_ != nullptr && paint_pending() && buttons_changed_; }
    // A page in layers.
    std::array<UiCanvas*, 4> layers_{};              // its other depths' canvases (this one is depth 2); all null: no layers
    std::vector<Group> groups_;                      // the page's groups so far (groups())
    bool group_break_ = true;                        // the next drawing starts a new group
    void note_group(int depth, Rect bounds);
    UiCanvas* route_ = nullptr;                      // where drawing calls go now (null: here)
    UiCanvas* layer_parent_ = nullptr;               // on a layer: the press layer whose page it is part of
    int held_pumps_ = 0;                             // frames a layer's finished paint has waited for the page's others
    bool shown_blank_ = true, pending_blank_ = true; // nothing but a clear to nothing: in the texture / in the newest list
    bool own_pending() const { return submitted_seq_ != applied_seq_; }
    bool results_in() const;                         // the painter has finished this canvas's newest paint
    void pump_own();                                 // this canvas's own results into its pixels and texture
    void clear_layers();                             // a page starts: its other layers clear

    // Deferred painting (set_painter).
    PagePainter* painter_ = nullptr;
    std::string name_;
    std::shared_ptr<PaintList> rec_;                 // the page being built since its clear
    std::shared_ptr<const PaintList> last_;          // the last one handed to the painter
    std::shared_ptr<void> mailbox_;                  // PagePainter::Mailbox: where the painter leaves this canvas's results
    uint64_t submitted_seq_ = 0, applied_seq_ = 0;
    uint64_t pump_count_ = 0;                        // frames, as this canvas counts them
    struct SubmitMark { uint64_t seq, pump; bool whole; };
    std::deque<SubmitMark> marks_;                   // when each commit still out was made
    std::vector<UiButton> shown_buttons_;            // the buttons of the page whose pixels are in the texture
    std::vector<UiButton> live_buttons_;             // while a paint is pending: the shown ones the new page still offers
    bool buttons_changed_ = false;                   // ... the new page's buttons are not the shown ones
    void settle_buttons();
    bool hidden_ = false;
    render::TextureId clear_tex_ = render::kInvalidTexture;
    std::unordered_map<uint64_t, std::shared_ptr<const TextMask>> kept_masks_;   // the last list's masks, by content
    std::unordered_map<uint64_t, std::shared_ptr<const TextMask>> rec_masks_;    // ... and those of the list being built
    const std::vector<uint8_t>* clear_src_ = nullptr;                            // clear_to(vector&): the copy kept of it
    std::shared_ptr<const std::vector<uint8_t>> clear_copy_;
    std::chrono::steady_clock::time_point record_t0_{};
    bool direct_timed_ = false;                      // no painter: record_t0_ is this paint's clear (WARLOK_PAINT_LOG)
    PaintStats stats_{};

    render::TextureManager* tex_mgr_ = nullptr;
    FontBank* fonts_ = nullptr;
    uint32_t w_ = 0;
    uint32_t h_ = 0;
    render::TextureId tex_id_ = render::kInvalidTexture;
    std::vector<uint8_t> pixels_;
    std::vector<UiButton> buttons_;
    bool dirty_ = true;
    ButtonStyle style_ = ButtonStyle::Casino;
    int button_px_ = 18;
};

} // namespace warlok::ui
