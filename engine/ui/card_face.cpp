#include "ui/card_face.h"
#include "render/asset_io.h"
#include "WarlokArtMap.h"
#include "stb/stb_image_write.h"

#include "core/log.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <functional>

namespace warlok::ui {

std::string fstr_to_utf8(const FString& fs) {
    std::string out;
    const TCHAR* p = *fs;
    if (!p) return out;
    out.reserve(static_cast<size_t>(fs.Len()));
    for (int32 i = 0; i < fs.Len(); ++i) {
        uint32_t ch = static_cast<uint16_t>(p[i]);
        if (ch < 0x80) out.push_back(static_cast<char>(ch));
        else if (ch < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (ch >> 6)));
            out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xE0 | (ch >> 12)));
            out.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
        }
    }
    return out;
}

FString utf8_to_fstr(const std::string& s) {
    return FString(s.c_str());
}

namespace {

const char* suit_symbol(WarlokCore::ESuit s) {
    switch (s) {
        case WarlokCore::ESuit::S: return "\xE2\x99\xA0"; // ♠
        case WarlokCore::ESuit::H: return "\xE2\x99\xA5"; // ♥
        case WarlokCore::ESuit::D: return "\xE2\x99\xA6"; // ♦
        case WarlokCore::ESuit::C: return "\xE2\x99\xA3"; // ♣
    }
    return "\xE2\x98\x85";
}

bool suit_is_red(WarlokCore::ESuit s) {
    return s == WarlokCore::ESuit::H || s == WarlokCore::ESuit::D;
}

std::string suit_lower(WarlokCore::ESuit s) {
    switch (s) {
        case WarlokCore::ESuit::S: return "s";
        case WarlokCore::ESuit::H: return "h";
        case WarlokCore::ESuit::D: return "d";
        case WarlokCore::ESuit::C: return "c";
    }
    return "s";
}

} // namespace

std::string monster_rig_id_for_card(const WarlokCore::FCard& card, float* out_height_cm) {
    FString mid = WarlokMonsters::MonsterIdOfCard(card);
    if (!mid.IsEmpty()) {
        const TCHAR* rig = WarlokMonsters::RigId(mid, out_height_cm);
        if (rig && *rig) {
            std::string rid = fstr_to_utf8(FString(rig));
            if (warlok::io::asset_exists("meshes/WarlokChess/Monsters/" + rid + "/SK_Mon_" + rid + ".glb")) {
                return rid;
            }
        }
    }
    // Classic card (no monster deck prefix): pick deterministic samurai/dragon/arcane/golem rig by suit & rank
    const char* pref = "sam";
    if (card.Suit == WarlokCore::ESuit::H) pref = "arc";
    else if (card.Suit == WarlokCore::ESuit::D) pref = "gol";
    else if (card.Suit == WarlokCore::ESuit::C) pref = "drg";
    int r = std::clamp(static_cast<int>(card.Rank), 2, 10);
    if (out_height_cm) *out_height_cm = 50.0f + (r - 2) * 3.5f;

    std::string cand;
    if (r >= 8) cand = std::string(pref) + "_" + std::to_string(r) + suit_lower(card.Suit);
    else if (r >= 5) cand = std::string(pref) + "_" + std::to_string(r) + (suit_is_red(card.Suit) ? "r" : "b");
    else cand = std::string(pref) + "_" + std::to_string(r);

    if (warlok::io::asset_exists("meshes/WarlokChess/Monsters/" + cand + "/SK_Mon_" + cand + ".glb")) {
        return cand;
    }
    return "sam_10s";
}

std::string monster_rig_id_for_piece(const WarlokCore::FPiece& piece, float* out_height_cm) {
    if (piece.Kind == WarlokCore::EPieceKind::Leader) {
        if (out_height_cm) *out_height_cm = 84.0f;
        return piece.Owner == 0 ? "sam_10s" : "und_10s";
    }
    if (piece.bHasCard) {
        return monster_rig_id_for_card(piece.Card, out_height_cm);
    }
    if (piece.bFusion && !piece.FusionCards.IsEmpty()) {
        std::string rig = monster_rig_id_for_card(piece.FusionCards[0], out_height_cm);
        if (out_height_cm) *out_height_cm = std::min(88.0f, (*out_height_cm) + 12.0f);
        return rig;
    }
    if (out_height_cm) *out_height_cm = 66.0f;
    return piece.Owner == 0 ? "sam_9s" : "drg_9c";
}

bool CardFaceCache::init(render::TextureManager* tex_mgr, FontBank* fonts) {
    tex_mgr_ = tex_mgr;
    fonts_ = fonts;
    // WarlokDS::CardBack(): the W1 back (WarlokDS.cpp:476-482), then the briefcase's.
    card_back_tex_ = tex_mgr_->load("ui_art/DS/card_w1_back.png", true);
    if (const CpuImage* b = fonts_->load_cpu_image("ui_art/DS/card_w1_back.png")) card_back_img_ = *b;
    if (card_back_tex_ == render::kInvalidTexture) card_back_tex_ = tex_mgr_->load("textures/WarlokChess/Menu/Briefcase/T_Brief_CardBack.png", true);
    if (card_back_tex_ == render::kInvalidTexture) {
        UiCanvas c;
        c.init(tex_mgr_, fonts_, 384, 536);
        c.clear(Color::hex(0x1C141E, 255));
        c.fill_rounded_rect({14, 14, 356, 508}, 22, Color::hex(0x6E1823, 255));
        c.stroke_rounded_rect({14, 14, 356, 508}, 22, 6, theme::kGold);
        c.stroke_rounded_rect({32, 32, 320, 472}, 16, 3, theme::kGoldDim);
        c.draw_text(FontRole::Display, 56, "WARLOK", 24, 210, 336, Align::Center, theme::kGoldBright);
        c.draw_text(FontRole::Title, 32, "\xE2\x99\xA0 \xE2\x99\xA5 \xE2\x99\xA6 \xE2\x99\xA3", 24, 290, 336, Align::Center, theme::kGold);
        c.commit();
        card_back_tex_ = c.texture_id();
    }
    return true;
}

void CardFaceCache::shutdown() {
    face_cache_.clear();
}

std::string CardFaceCache::face_key(const WarlokCore::FCard& card) {
    return fstr_to_utf8(card.Id) + "#" + std::to_string(card.Rank) + "#" + std::to_string(static_cast<int>(card.Suit));
}

const CpuImage* CardFaceCache::get_card_face_image(const WarlokCore::FCard& card) {
    const std::string key = face_key(card);
    if (face_img_cache_.find(key) == face_img_cache_.end()) get_card_face(card);
    auto it = face_img_cache_.find(key);
    return it == face_img_cache_.end() ? nullptr : &it->second;
}

// --- WarlokDS's W1 "worn poker" face (Source/WarlokChess/WarlokDS.cpp BuildCard 568-668, ApplyCard 745-899) -----------
namespace {

constexpr int kCardW = 734, kCardH = 1024;     // WarlokDS.h CardW x CardH (63 x 88 mm)

const std::array<float, 256>& srgb_lut() {
    static const std::array<float, 256> lut = [] {
        std::array<float, 256> t{};
        for (int i = 0; i < 256; ++i) {
            const float c = i / 255.0f;
            t[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }
        return t;
    }();
    return lut;
}
uint8_t to_srgb8(float l) {
    l = std::clamp(l, 0.0f, 1.0f);
    const float c = l <= 0.0031308f ? l * 12.92f : 1.055f * std::pow(l, 1.0f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(std::lround(c * 255.0f));
}

struct Painter {
    uint8_t* px;
    int w, h;

    void over(int x, int y, float r, float g, float b, float a) {   // straight alpha, sRGB values 0..255
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.0f) return;
        uint8_t* d = &px[(static_cast<size_t>(y) * w + x) * 4];
        const float da = d[3] / 255.0f;
        const float oa = a + da * (1.0f - a);
        if (oa <= 0.0f) return;
        d[0] = static_cast<uint8_t>(std::clamp((r * a + d[0] * da * (1.0f - a)) / oa, 0.0f, 255.0f));
        d[1] = static_cast<uint8_t>(std::clamp((g * a + d[1] * da * (1.0f - a)) / oa, 0.0f, 255.0f));
        d[2] = static_cast<uint8_t>(std::clamp((b * a + d[2] * da * (1.0f - a)) / oa, 0.0f, 255.0f));
        d[3] = static_cast<uint8_t>(std::clamp(oa * 255.0f, 0.0f, 255.0f));
    }

    void fill(float x0, float y0, float bw, float bh, Color c) {
        for (int y = std::max(0, int(y0)); y < std::min(h, int(std::ceil(y0 + bh))); ++y)
            for (int x = std::max(0, int(x0)); x < std::min(w, int(std::ceil(x0 + bw))); ++x) over(x, y, c.r, c.g, c.b, c.a / 255.0f);
    }

    // An image into (x, y, bw, bh) from its UV window, bilinear, multiplied in linear light by `tint` (UMG's
    // ColorAndOpacity), optionally turned 180 degrees about the box centre.
    void image(const CpuImage* img, float x0, float y0, float bw, float bh, float u0, float v0, float u1, float v1,
               const float tint[3], float alpha = 1.0f, bool rot180 = false) {
        if (!img || img->w <= 0 || img->h <= 0) return;
        const auto& L = srgb_lut();
        for (int y = std::max(0, int(y0)); y < std::min(h, int(std::ceil(y0 + bh))); ++y) {
            for (int x = std::max(0, int(x0)); x < std::min(w, int(std::ceil(x0 + bw))); ++x) {
                float lx = (x + 0.5f - x0) / bw, ly = (y + 0.5f - y0) / bh;
                if (rot180) { lx = 1.0f - lx; ly = 1.0f - ly; }
                if (lx < 0 || ly < 0 || lx > 1 || ly > 1) continue;
                const float sx = (u0 + (u1 - u0) * lx) * img->w - 0.5f, sy = (v0 + (v1 - v0) * ly) * img->h - 0.5f;
                const int ix = static_cast<int>(std::floor(sx)), iy = static_cast<int>(std::floor(sy));
                const float fx = sx - ix, fy = sy - iy;
                float acc[4] = { 0, 0, 0, 0 };
                for (int k = 0; k < 4; ++k) {
                    const int cx = std::clamp(ix + (k & 1), 0, img->w - 1), cy = std::clamp(iy + (k >> 1), 0, img->h - 1);
                    const float wgt = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy);
                    const uint8_t* sp = &img->rgba[(static_cast<size_t>(cy) * img->w + cx) * 4];
                    const float a = sp[3] / 255.0f;
                    acc[0] += L[sp[0]] * a * wgt; acc[1] += L[sp[1]] * a * wgt; acc[2] += L[sp[2]] * a * wgt; acc[3] += a * wgt;
                }
                if (acc[3] <= 1e-4f) continue;
                over(x, y, to_srgb8(acc[0] / acc[3] * tint[0]), to_srgb8(acc[1] / acc[3] * tint[1]), to_srgb8(acc[2] / acc[3] * tint[2]),
                     acc[3] * alpha);
            }
        }
    }

    // A text mask with its line box's top-left at (x, y) in box space, scaled across by sx about the box's centre
    // line, optionally turned 180 degrees in the box (bx, by, bw, bh).
    void text(const TextMask& m, float x, float y, float sx, Color c, float bx, float by, float bw, float bh, bool rot180) {
        if (m.w <= 0) return;
        const float x0 = bx, y0 = by, x1 = bx + bw, y1 = by + bh;
        for (int py = std::max(0, int(y0) - 2); py < std::min(h, int(std::ceil(y1)) + 2); ++py) {
            for (int pxl = std::max(0, int(x0) - 2); pxl < std::min(w, int(std::ceil(x1)) + 2); ++pxl) {
                float lx = pxl + 0.5f - bx, ly = py + 0.5f - by;
                if (rot180) { lx = bw - lx; ly = bh - ly; }
                const float mx = (lx - x) / sx - 0.5f, my = ly - y - 0.5f;
                const int ix = static_cast<int>(std::floor(mx)), iy = static_cast<int>(std::floor(my));
                if (ix < -1 || iy < -1 || ix >= m.w || iy >= m.h) continue;
                const float fx = mx - ix, fy = my - iy;
                float cov = 0.0f;
                for (int k = 0; k < 4; ++k) {
                    const int cx = ix + (k & 1), cy = iy + (k >> 1);
                    if (cx < 0 || cy < 0 || cx >= m.w || cy >= m.h) continue;
                    cov += m.a[static_cast<size_t>(cy) * m.w + cx] / 255.0f * ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy);
                }
                over(pxl, py, c.r, c.g, c.b, cov * c.a / 255.0f);
            }
        }
    }
};

struct W1Text {
    FontBank* fonts;
    Painter* p;
    // A UTextBlock in a canvas slot (bx, by, bw, bh): its line box's top at the slot's top, justified across it.
    void put(FontRole role, int px, const std::string& s, float tracking, int outline, Color ink, float bx, float by, float bw,
             float bh, Align al, float scale_x = 1.0f, bool rot180 = false) {
        if (s.empty()) return;
        const TextMask m = fonts->render_text_mask(role, px, s, tracking, outline);
        const float tw = (m.w - 2.0f * outline - 4.0f) * scale_x;
        float x = 0.0f;
        if (al == Align::Center) x = (bw - tw) * 0.5f;
        else if (al == Align::Right) x = bw - tw;
        // the mask carries the outline and a pixel round the line box
        const float mx = x - (outline + 1) * scale_x - (scale_x != 1.0f ? (1.0f - scale_x) * 0.0f : 0.0f);
        p->text(m, mx, -static_cast<float>(outline), scale_x, ink, bx, by, bw, bh > 0 ? bh : static_cast<float>(m.h), rot180);
    }
    // WarlokDS FitFontPx: the largest px from hi down to lo (1 px steps) at which s fits w.
    int fit(FontRole role, const std::string& s, float w, int hi, int lo, float tracking) {
        for (int px = hi; px > lo; --px) if (fonts->measure_text_ex(role, px, s, tracking) <= w) return px;
        return lo;
    }
    // WarlokDSPriv::EvenLines: a line too wide broken at the space nearest its middle.
    std::vector<std::string> even_lines(FontRole role, int px, const std::string& s, float w, float tracking) {
        if (fonts->measure_text_ex(role, px, s, tracking) <= w || s.find(' ') == std::string::npos) return { s };
        size_t best = std::string::npos;
        float best_w = 1e9f;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] != ' ') continue;
            const float wide = std::max(fonts->measure_text_ex(role, px, s.substr(0, i), tracking),
                                        fonts->measure_text_ex(role, px, s.substr(i + 1), tracking));
            if (wide < best_w) { best_w = wide; best = i; }
        }
        if (best == std::string::npos) return { s };
        return { s.substr(0, best), s.substr(best + 1) };
    }
};

std::string upper(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// A /Game/... texture path as the cooker writes it.
std::string cooked_tex(const FString& game_path) {
    std::string s = fstr_to_utf8(game_path);
    if (s.rfind("/Game/", 0) != 0) return std::string();
    s = s.substr(6);
    if (const size_t dot = s.find('.'); dot != std::string::npos) s = s.substr(0, dot);
    return "textures/" + s + ".png";
}

const char* role_of_moves(WarlokCore::FMoveSet moves) {
    switch (WarlokCore::PrimaryMove(moves)) {
        case WarlokCore::EMove::Pawn: return "pawn";
        case WarlokCore::EMove::Knight: return "knight";
        case WarlokCore::EMove::Bishop: return "bishop";
        case WarlokCore::EMove::Rook: return "rook";
        case WarlokCore::EMove::Queen: return "queen";
        default: return "king";
    }
}

} // namespace

render::TextureId CardFaceCache::get_card_face(const WarlokCore::FCard& card) {
    const std::string key = face_key(card);
    auto it = face_cache_.find(key);
    if (it != face_cache_.end()) return it->second;
    // Asked for on the loader's worker and not in yet: it commits the painted face now or waits for the one being
    // painted (true), or takes a queued one back so it is painted here, the old way (false).
    if (miss_hook_ && miss_hook_(key)) {
        it = face_cache_.find(key);
        if (it != face_cache_.end()) return it->second;
    }
    return resolve_face(face_spec(card));
}

render::TextureId CardFaceCache::get_fusion_face(const TArray<WarlokCore::FCard>& cards) {
    FaceSpec spec;
    if (!fusion_face_spec(cards, spec)) return render::kInvalidTexture;
    auto it = face_cache_.find(spec.key);
    if (it != face_cache_.end()) return it->second;
    if (miss_hook_ && miss_hook_(spec.key)) {
        it = face_cache_.find(spec.key);
        if (it != face_cache_.end()) return it->second;
    }
    return resolve_face(spec);
}

// The blocking way: painted and committed on the calling thread.
render::TextureId CardFaceCache::resolve_face(const FaceSpec& spec) {
    const auto t0 = std::chrono::steady_clock::now();
    const render::TextureId id = commit_face(spec.key, paint_face_image(spec, *fonts_));
    if (late_log_) {
        WARLOK_LOG_LATE_LOAD("face %s %.1f ms", spec.key.c_str(),
                             std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    return id;
}

// FaceFromCore (WarlokDS.cpp:1649-1682): a number card is its monster; J / Q / A spells (J "Power-Up"), K a trap. Everything
// the painter takes from the rules, read here on the frame thread.
CardFaceCache::FaceSpec CardFaceCache::face_spec(const WarlokCore::FCard& card) const {
    FaceSpec s;
    s.key = face_key(card);
    s.is_num = WarlokCore::IsNumber(card);
    s.is_trap = !s.is_num && WarlokCore::IsTrapCard(card);
    s.suit = static_cast<int>(card.Suit);
    s.red = suit_is_red(card.Suit);
    if (s.is_num) s.role = role_of_moves(WarlokCore::CardMoveSet(card));
    else s.role = card.Rank == 11 ? "knight" : card.Rank == 12 ? "queen" : card.Rank == 13 ? "rook" : "bishop";
    s.art = cooked_tex(WarlokArt::CardTexturePath(card));
    if (s.is_num && (s.art.empty() || !warlok::io::asset_exists(s.art))) {
        // The painter's second choice when the card's own art is missing: its monster's card art.
        const std::string rig = monster_rig_id_for_card(card);
        s.art_fallback = "textures/WarlokChess/Monsters/" + rig + "/T_Card_" + rig + ".png";
    }
    s.rank = fstr_to_utf8(WarlokCore::RankLabel(card.Rank));
    s.name = upper(fstr_to_utf8(s.is_num ? WarlokCore::MonsterName(card) : WarlokCore::RoyalCardName(card)));
    if (s.is_num) {
        // The type line "TYPE · ELEMENT · HOME +N".
        const WarlokCore::EElement elem = WarlokCore::CardElement(card);
        std::string line = upper(fstr_to_utf8(WarlokCore::MonsterType(card)));
        auto add = [&](const std::string& part) {
            if (part.empty()) return;
            line = line.empty() ? part : line + " \xC2\xB7 " + part;
        };
        if (elem != WarlokCore::EElement::None) {
            add(upper(fstr_to_utf8(WarlokCore::ElementName(elem))));
            add(upper(fstr_to_utf8(WarlokCore::HomeTerrainHint(elem))));
        }
        s.type_line = line;
        s.atk = std::to_string(WarlokCore::MonsterAtk(card));
        s.def = std::to_string(WarlokCore::MonsterDef(card));
        s.body = upper(fstr_to_utf8(WarlokCore::MonsterEffectText(card)));
    } else {
        s.kind_label = card.Rank == 11 ? "POWER-UP" : s.is_trap ? "TRAP" : "SPELL";
        s.body = upper(fstr_to_utf8(WarlokCore::RoyalCardText(card)));
    }
    return s;
}

// A fusion (WarlokDS::FaceFromFusion / FaceFromPiece) is drawn as a monster on the fusion frame.
CardFaceCache::FaceSpec CardFaceCache::leader_face_spec(const std::string& name, const FString& art_game_path, int atk, int def) const {
    FaceSpec s;
    s.key = "leader:" + name + ":" + std::to_string(atk) + "/" + std::to_string(def);
    s.is_num = true;   // the monster frame with its stats (FaceFromPiece: Kind Monster, bStats)
    s.role = "king";
    s.art = cooked_tex(art_game_path);
    s.rank = "K";
    s.name = upper(name);
    s.type_line = "LEADER";
    s.atk = std::to_string(atk);
    s.def = std::to_string(def);
    return s;
}

bool CardFaceCache::fusion_face_spec(const TArray<WarlokCore::FCard>& cards, FaceSpec& out) const {
    WarlokCore::FFusionResult fr;
    if (cards.Num() < 2 || !WarlokCore::FusionResult(cards, fr)) return false;
    WarlokCore::FPiece p;
    p.Owner = 0;
    p.Kind = WarlokCore::EPieceKind::Monster;
    p.Name = fr.Name;
    p.BaseAtk = fr.Atk;
    p.BaseDef = fr.Def;
    p.Moves = fr.Moves;
    p.Element = fr.Element;
    p.bFusion = true;
    p.FusionHand = fr.Hand;
    p.FusionCards = cards;
    FaceSpec s;
    s.fusion = true;
    s.is_num = true;
    s.name = upper(fstr_to_utf8(fr.Name));
    s.art = cooked_tex(WarlokArt::PieceTexturePath(p));
    std::string line = upper(fstr_to_utf8(WarlokCore::HandName(fr.Hand)));
    if (fr.Element != WarlokCore::EElement::None) {
        line += " \xC2\xB7 " + upper(fstr_to_utf8(WarlokCore::ElementName(fr.Element)));
        const std::string home = upper(fstr_to_utf8(WarlokCore::HomeTerrainHint(fr.Element)));
        if (!home.empty()) line += " \xC2\xB7 " + home;
    }
    s.type_line = line;
    s.body = upper(fstr_to_utf8(WarlokCore::FusionBurstText(fr.Hand)));
    s.role = role_of_moves(fr.Moves);
    s.suit = static_cast<int>(cards[0].Suit);
    s.red = suit_is_red(cards[0].Suit);
    s.rank = "F";
    s.atk = std::to_string(fr.Atk);
    s.def = std::to_string(fr.Def);
    s.key = "fusion#" + s.name + "#" + std::to_string(s.suit) + "#" + std::to_string(fr.Atk) + "#" + std::to_string(fr.Def);
    out = std::move(s);
    return true;
}

// The painter: CPU only (a canvas with no texture), reading the fonts and images of the bank it is given and nothing
// else, so it runs on any thread that has a bank of its own.
CpuImage CardFaceCache::paint_face_image(const FaceSpec& sp, FontBank& bank) {
    FontBank* const fonts_ = &bank;
    const bool is_num = sp.is_num, is_trap = sp.is_trap, red = sp.red;
    const bool fusion = sp.fusion;
    const Color ink = red ? Color::hex(0x961820) : Color::hex(0x1E1A1C);
    const Color cream = Color::hex(0xF1E6CC);
    const std::string& role = sp.role;

    UiCanvas c;
    c.init(nullptr, fonts_, kCardW, kCardH);
    c.clear(Color::rgba(0, 0, 0, 0));
    Painter pt{ c.pixels(), kCardW, kCardH };
    W1Text tx{ fonts_, &pt };
    const float white[3] = { 1.0f, 1.0f, 1.0f };
    const std::string ds = "ui_art/DS/";

    // 2. The art in its window (90, 78) 554 x 548: a taller image keeps its top (CardArtUV), times the print tint.
    {
        const CpuImage* art = sp.art.empty() ? nullptr : fonts_->load_cpu_image(sp.art);
        if (!art && !sp.art_fallback.empty()) art = fonts_->load_cpu_image(sp.art_fallback);
        if (art) {
            const float ar = static_cast<float>(art->w) / art->h, wr = 554.0f / 548.0f;
            float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
            if (ar < wr) v1 = ar / wr;
            else { u0 = (1.0f - wr / ar) * 0.5f; u1 = 1.0f - u0; }
            const auto& L = srgb_lut();
            const float print[3] = { L[240], L[227], L[204] };
            pt.image(art, 90, 78, 554, 548, u0, v0, u1, v1, print);
        } else {
            pt.fill(90, 78, 554, 548, red ? Color::hex(0x2A0006) : Color::hex(0x101014));
        }
    }
    // 3. The printed frame for the kind and the suit's colour.
    const char* kind = fusion ? "fusion" : is_num ? "monster" : is_trap ? "trap" : "spell";
    pt.image(fonts_->load_cpu_image(ds + "card_w1_" + (red ? "red_" : "black_") + kind + ".png"), 0, 0, kCardW, kCardH, 0, 0, 1, 1, white);

    // 4. Corner indices: the rank (SerifMed 116, outline 2) and the suit, the bottom-right pair turned 180 degrees.
    {
        const std::string& rank = sp.rank;
        const float sx = rank.size() >= 2 ? 0.68f : 1.0f;
        tx.put(FontRole::SerifMed, 116, rank, 0.0f, 2, ink, 0, 4, 132, 140, Align::Center, sx);
        tx.put(FontRole::SerifMed, 116, rank, 0.0f, 2, ink, 602, 880, 132, 140, Align::Center, sx, true);
        static const char* suit_icon[4] = { "ic_spade.png", "ic_heart.png", "ic_diamond.png", "ic_club.png" };
        const CpuImage* si = fonts_->load_cpu_image(ds + suit_icon[std::clamp(sp.suit, 0, 3)]);
        const auto& L = srgb_lut();
        const float ink_l[3] = { L[ink.r], L[ink.g], L[ink.b] };
        pt.image(si, 23, 134, 86, 86, 0, 0, 1, 1, ink_l);
        pt.image(si, 625, 804, 86, 86, 0, 0, 1, 1, ink_l, 1.0f, true);
        // 6. the role emblem before the type line
        if (is_num) pt.image(fonts_->load_cpu_image(ds + "ic_" + role + ".png"), 92, 850, 32, 32, 0, 0, 1, 1, ink_l);
    }
    // 5. The name in printed capitals centred on y 676 (SerifMed 48 down to 22, tracking 2 x size / 40, outline 1).
    {
        const std::string& name = sp.name;
        const int sz = tx.fit(FontRole::SerifMed, name, 548.0f, 48, 22, 0.0f);
        tx.put(FontRole::SerifMed, sz, name, 2.0f * sz / 40.0f, 1, ink, 80, 676.0f - 0.62f * sz, 574, 1.5f * sz, Align::Center);
    }
    if (is_num) {
        // 6. The type line "TYPE · ELEMENT · HOME +N" (PoppinsSemi 22..13, tracking 0.6) at (130, 850) w 458.
        const std::string& line = sp.type_line;
        const int tsz = tx.fit(FontRole::Body, line, 458.0f, 22, 13, 0.6f);
        tx.put(FontRole::Body, tsz, line, 0.6f, 0, ink, 130, 850, 458, 34, Align::Left);

        // ATK and DEF in cream on the printed band (centre 337, 776): "ATK" Serif 30 + number SerifMed 96, a 80 x 3 rule.
        const std::string& atk = sp.atk;
        const std::string& def = sp.def;
        const float wl = fonts_->measure_text_ex(FontRole::Serif, 30, "ATK", 2.0f), wd = fonts_->measure_text_ex(FontRole::Serif, 30, "DEF", 2.0f);
        const float wa = fonts_->measure_text_ex(FontRole::SerifMed, 96, atk, 0.0f), wb = fonts_->measure_text_ex(FontRole::SerifMed, 96, def, 0.0f);
        const float total = wl + 10 + wa + 24 + 80 + 24 + wd + 10 + wb;
        float x = 337.0f - total * 0.5f;
        const TextMask ml = fonts_->render_text_mask(FontRole::Serif, 30, "ATK", 2.0f, 1);
        const TextMask mn = fonts_->render_text_mask(FontRole::SerifMed, 96, atk, 0.0f, 1);
        const float hl = ml.h - 2.0f, hn = mn.h - 2.0f; // line boxes (less the outline)
        tx.put(FontRole::Serif, 30, "ATK", 2.0f, 1, cream, x, 776.0f - hl * 0.5f, wl + 4, hl, Align::Left); x += wl + 10;
        tx.put(FontRole::SerifMed, 96, atk, 0.0f, 1, cream, x, 776.0f - hn * 0.5f, wa + 4, hn, Align::Left); x += wa + 24;
        pt.fill(x, 774.5f, 80, 3, cream); x += 80 + 24;
        tx.put(FontRole::Serif, 30, "DEF", 2.0f, 1, cream, x, 776.0f - hl * 0.5f, wd + 4, hl, Align::Left); x += wd + 10;
        tx.put(FontRole::SerifMed, 96, def, 0.0f, 1, cream, x, 776.0f - hn * 0.5f, wb + 4, hn, Align::Left);

        // The effect in bold capitals under the type line: two even lines in 502 x 76 at (86, 886), 32 / 28 px down to 18.
        const std::string& body = sp.body;
        if (!body.empty()) {
            int px = body.size() <= 18 ? 32 : 28;
            std::vector<std::string> lines;
            for (;;) {
                lines = tx.even_lines(FontRole::Body, px, body, 502.0f, 0.6f);
                int n = 0;
                for (const auto& l : lines) n += std::max(1, static_cast<int>(std::ceil(fonts_->measure_text_ex(FontRole::Body, px, l, 0.6f) / 502.0f)));
                if (n * px * 1.2f <= 76.0f || px <= 18) break;
                px = std::max(18, px - 2);
            }
            const float lh = fonts_->render_text_mask(FontRole::Body, px, "A", 0.6f, 0).h;
            for (size_t i = 0; i < lines.size(); ++i) {
                tx.put(FontRole::Body, px, lines[i], 0.6f, 0, ink, 86, 886.0f + i * lh, 502, lh, Align::Center);
            }
        }
    } else {
        // 7. A spell or trap: its kind under the band (Serif 30, tracking 3, outline 1) and what it does in cream on it.
        const std::string& kl = sp.kind_label;
        tx.put(FontRole::Serif, 30, kl, 3.0f, 1, ink, 86, 880, 502, 44, Align::Center);
        const std::string& body = sp.body;
        if (!body.empty()) {
            int px = body.size() <= 20 ? 38 : 34;
            std::vector<std::string> lines;
            int n = 1;
            for (;;) {
                lines = tx.even_lines(FontRole::Body, px, body, 474.0f, 0.6f);
                n = 0;
                for (const auto& l : lines) n += std::max(1, static_cast<int>(std::ceil(fonts_->measure_text_ex(FontRole::Body, px, l, 0.6f) / 474.0f)));
                if (n * px * 1.2f <= 110.0f || px <= 18) break;
                px = std::max(18, px - 2);
            }
            const float box_h = std::min(120.0f, n * px * 1.28f + 10.0f);
            const float lh = fonts_->render_text_mask(FontRole::Body, px, "A", 0.6f, 0).h;
            const float top = 776.0f - 0.5f * box_h;
            for (size_t i = 0; i < lines.size(); ++i) {
                tx.put(FontRole::Body, px, lines[i], 0.6f, 0, cream, 100, top + i * lh, 474, lh, Align::Center);
            }
        }
    }
    // 9. The wear over everything (card_w1_wear_<0..3>, a stable pick per card).
    {
        const size_t hsh = std::hash<std::string>{}(sp.key);
        pt.image(fonts_->load_cpu_image(ds + "card_w1_wear_" + std::to_string(hsh % 4) + ".png"), 0, 0, kCardW, kCardH, 0, 0, 1, 1, white);
    }
    return c.take_image();
}

// The face's texture and its CPU copy, kept under its key: frame thread. The texture is the one a canvas made for it
// before (dynamic RGBA8 sRGB, one level, clamped), with the painted pixels as its first upload: nothing waits on the GPU
// once frames are running (TextureManager::submit_upload).
render::TextureId CardFaceCache::commit_face(const std::string& key, CpuImage&& img) {
    auto it = face_cache_.find(key);
    if (it != face_cache_.end()) return it->second;
    render::TextureId id = render::kInvalidTexture;
    if (img.w > 0 && img.h > 0 && img.rgba.size() == static_cast<size_t>(img.w) * img.h * 4) {
        // Card faces are write-once: upload with a full GPU mip chain and clamped 4x anisotropic sampling so text stays
        // tack-sharp at every angle and viewing distance (Playtest 29).
        id = tex_mgr_->upload_image(img.rgba.data(), static_cast<uint32_t>(img.w), static_cast<uint32_t>(img.h), true);
        tex_mgr_->set_clamp(id, true);
    }
    face_cache_[key] = id;
    face_img_cache_[key] = std::move(img);
    // Development: WARLOK_DUMP_CARDS=<dir> writes each face as it is painted (comparing against Unreal's W1).
    if (const char* dir = std::getenv("WARLOK_DUMP_CARDS")) {
        const CpuImage& im = face_img_cache_[key];
        std::string name = key;
        for (auto& ch : name) if (!std::isalnum(static_cast<unsigned char>(ch))) ch = '_';
        stbi_write_png((std::string(dir) + "/card_" + name + ".png").c_str(), im.w, im.h, 4, im.rgba.data(), im.w * 4);
    }
    return id;
}

} // namespace warlok::ui
