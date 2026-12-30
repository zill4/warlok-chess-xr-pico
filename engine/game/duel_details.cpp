// A card's details as Unreal's XR shows them (2026-12-04, Source/WarlokChessXR/WarlokXRCardHand.cpp): the plaque beside a
// held or hovered card (UWarlokXRDetailWidget; CardDetail, DetailFor, DetailForPiece) and the inspect view, a card's
// face with its details where you looked (Inspect, UpdateInspect).

#include "game/warlok_xr_game.h"
#include "core/motion.h"
#include "core/log.h"

#include <cstdlib>
#include "WarlokPlays.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace warlok::game {

namespace {

using ui::Color;
using ui::FontRole;
const Color kGoldHi = Color::hex(0xF0D890);
const Color kIvory = Color::hex(0xE7E7E4);
const Color kAsh2 = Color::hex(0xB8B8B4);
const Color kTeal = Color::hex(0x0A5A50);
const Color kVoid2 = Color::hex(0x1C1C22);

std::string upper(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
std::string u8(const FString& s) { return ui::fstr_to_utf8(s); }
const char* sep() { return "  \xC2\xB7  "; }

// WarlokDS::MoveCells: the 5 x 5 grid's cells a move set reaches (strict DotR: the four steps, run v2 the diagonals too).
std::vector<glm::ivec2> move_cells(WarlokCore::FMoveSet set) {
    std::vector<glm::ivec2> out;
    auto add = [&](std::initializer_list<glm::ivec2> l) {
        for (const auto& p : l) if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    };
    using WarlokCore::EMove;
    if (!WarlokCore::GChessMoveSets) {
        add({ { 0, 1 }, { 0, -1 }, { 1, 0 }, { -1, 0 } });
        if (WarlokCore::GDiagonalSteps) add({ { 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 } });
        return out;
    }
    if (WarlokCore::HasMove(set, EMove::King)) add({ { 0, 1 }, { 0, -1 }, { 1, 0 }, { -1, 0 }, { 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 } });
    if (WarlokCore::HasMove(set, EMove::Knight)) add({ { 1, 2 }, { 2, 1 }, { -1, 2 }, { -2, 1 }, { 1, -2 }, { 2, -1 }, { -1, -2 }, { -2, -1 } });
    if (WarlokCore::HasMove(set, EMove::Bishop) || WarlokCore::HasMove(set, EMove::Queen))
        add({ { 1, 1 }, { 2, 2 }, { -1, 1 }, { -2, 2 }, { 1, -1 }, { 2, -2 }, { -1, -1 }, { -2, -2 } });
    if (WarlokCore::HasMove(set, EMove::Rook) || WarlokCore::HasMove(set, EMove::Queen))
        add({ { 0, 1 }, { 0, 2 }, { 0, -1 }, { 0, -2 }, { 1, 0 }, { 2, 0 }, { -1, 0 }, { -2, 0 } });
    if (WarlokCore::HasMove(set, EMove::Pawn)) add({ { 0, 1 }, { 1, 1 }, { -1, 1 } });
    return out;
}

const char* role_word(WarlokCore::FMoveSet set) {
    if (set == 0) return "king";
    switch (WarlokCore::PrimaryMove(set)) {
        case WarlokCore::EMove::Queen: return "queen";
        case WarlokCore::EMove::Rook: return "rook";
        case WarlokCore::EMove::Bishop: return "bishop";
        case WarlokCore::EMove::Knight: return "knight";
        case WarlokCore::EMove::Pawn: return "pawn";
        default: return "king";
    }
}

} // namespace

// CardDetail + DetailFor (WarlokXRCardHand.cpp:2680-2741).
WarlokXrGame::CardDetailInfo WarlokXrGame::detail_for_card(const WarlokCore::FCard& card, bool with_fuse) const {
    CardDetailInfo d;
    const bool num = WarlokCore::IsNumber(card);
    d.name = upper(u8(num ? WarlokCore::MonsterName(card) : WarlokCore::RoyalCardName(card)));
    if (num) {
        const WarlokCore::EElement el = WarlokCore::CardElement(card);
        d.kind = upper(u8(WarlokCore::MonsterType(card))) + sep() + upper(u8(WarlokCore::ElementName(el))) + sep() + u8(WarlokCore::HomeTerrainHint(el));
        d.atk = WarlokCore::MonsterAtk(card);
        d.def = WarlokCore::MonsterDef(card);
        d.stats = "ATK " + std::to_string(d.atk) + "   DEF " + std::to_string(d.def);
        d.suit = static_cast<int>(card.Suit);
        const WarlokCore::FMoveSet set = WarlokCore::CardMoveSet(card);
        d.role = WarlokCore::GChessMoveSets ? upper(std::string(role_word(set)) + " MOVES")
                                            : u8(WarlokCore::HomeTerrainHint(el)) + " (" + std::to_string(WarlokCore::GFavorableSteps) + " STEPS)" + sep() +
                                                  u8(WarlokCore::RivalTerrainHint(el));
        d.move = move_cells(set);
        d.grid = true;
    } else if (WarlokCore::IsTrapCard(card)) {
        d.kind = std::string("TRAP") + sep() + "SET FACE-DOWN NEXT TO YOUR LEADER";
    } else {
        if (!WarlokCore::GAllowFaceDown) {
            d.kind = card.Rank == 11 ? std::string("POWER-UP") + sep() + "DROP ON ONE OF YOUR MONSTERS"
                                     : std::string("SPELL") + sep() + "DROP ON THE BOARD TO CAST";
        } else {
            d.kind = card.Rank == 11 ? std::string("POWER-UP") + sep() + "SET IT FACE-DOWN, OR FACE-UP ON YOUR MONSTER"
                                     : std::string("SPELL") + sep() + "SET IT FACE-DOWN, OR FACE-UP TO CAST NOW";
        }
    }
    d.body = u8(num ? WarlokCore::MonsterEffectText(card) : WarlokCore::RoyalCardText(card));
    if (d.body.empty() && !num) d.body = card.Rank == 11 ? "Power-Up" : WarlokCore::IsTrapCard(card) ? "Trap" : "Spell";
    if (!with_fuse) return d;
    // What it fuses with: pairs in your hand, and your monsters next to your leader it would fuse into.
    std::vector<std::string> pairs;
    int hosts = 0;
    for (const auto& o : duel_.Players[0].Hand) {
        WarlokCore::FFusionResult fr;
        TArray<WarlokCore::FCard> two;
        two.Add(card);
        two.Add(o);
        if (o.Id != card.Id && WarlokCore::FusionResult(two, fr)) pairs.push_back(u8(WarlokCore::CardLabel(o)));
    }
    if (const auto* l = WarlokCore::LeaderOf(duel_, 0)) {
        for (const auto& p : duel_.Pieces) {
            if (p.Owner != 0 || p.Kind != WarlokCore::EPieceKind::Monster) continue;
            if (std::max(std::abs(p.X - l->X), std::abs(p.Y - l->Y)) != 1) continue;
            TArray<WarlokCore::FCard> all = p.bFusion ? p.FusionCards : TArray<WarlokCore::FCard>();
            if (!p.bFusion && p.bHasCard) all.Add(p.Card);
            if (all.Num() == 0) continue;
            all.Add(card);
            WarlokCore::FFusionResult fr;
            if (all.Num() <= 5 && WarlokCore::FusionResult(all, fr)) ++hosts;
        }
    }
    std::string fuse;
    if (!pairs.empty()) {
        fuse = "PAIRS WITH";
        for (const auto& p : pairs) fuse += " " + p;
        fuse += " IN YOUR HAND";
    }
    if (hosts > 0) fuse += (fuse.empty() ? "" : "\n") + std::string("FUSES INTO ") + std::to_string(hosts) + " OF YOUR MONSTERS";
    d.fuse = fuse.empty() ? "NO FUSION IN YOUR HAND" : fuse;
    return d;
}

// DetailForPiece (WarlokXRCardHand.cpp:2914-2981).
WarlokXrGame::CardDetailInfo WarlokXrGame::detail_for_piece(const WarlokCore::FPiece& p) const {
    CardDetailInfo d;
    const char* whose = p.Owner == 0 ? "YOUR" : "RIVAL'S";
    if (WarlokCore::IsHiddenFrom(p, 0)) {
        d.name = "FACE-DOWN CARD";
        d.kind = std::string(whose) + " HIDDEN CARD" + sep() + u8(WarlokCore::HiddenCardKind());
        d.role = WarlokCore::GChessMoveSets ? "MOVES LIKE A KING WHILE FACE-DOWN" : "MOVES 1 SQUARE";
        d.body = u8(WarlokCore::HiddenCardAdvice());
        return d;
    }
    if (p.bHasCard) d = detail_for_card(p.Card, true);
    else d.name = upper(u8(p.Name));
    if (p.Kind == WarlokCore::EPieceKind::Monster) {
        const int atk = WarlokCore::EffectiveAtk(duel_, p), def = WarlokCore::EffectiveDef(duel_, p);
        const char* stance = p.bFaceDown ? "FACE-DOWN" : (p.Stance == WarlokCore::EStance::Def ? "IN DEF" : "IN ATK");
        d.kind = p.bFusion ? std::string(whose) + " FUSION" + sep() + upper(u8(WarlokCore::HandName(p.FusionHand))) + sep() + stance
                           : std::string(whose) + " " + (p.bHasCard ? upper(u8(WarlokCore::MonsterType(p.Card))) : std::string("MONSTER")) + sep() +
                                 (p.bHasCard ? upper(u8(WarlokCore::ElementName(p.Element))) : std::string("-")) + sep() + stance;
        d.atk = atk;
        d.def = def;
        d.stats = "ATK " + std::to_string(atk) + "  DEF " + std::to_string(def);
        if (p.bHasCard) d.suit = static_cast<int>(p.Card.Suit);
        d.move = move_cells(p.Moves);
        d.grid = true;
        const std::string role = upper(role_word(p.Moves));
        d.role = p.bFaceDown ? "MOVES LIKE A KING WHILE FACE-DOWN (" + role + " FACE-UP)" : role + " MOVES";
        std::vector<std::string> notes;
        if (!WarlokCore::GChessMoveSets) {
            d.role = p.bFaceDown ? "MOVES 1 \xC2\xB7 FACE-DOWN"
                   : (p.Element != WarlokCore::EElement::None
                          ? u8(WarlokCore::HomeTerrainHint(p.Element)) + " (" + std::to_string(WarlokCore::GFavorableSteps) + " STEPS) \xC2\xB7 " +
                                u8(WarlokCore::RivalTerrainHint(p.Element))
                          : std::string(WarlokCore::GDiagonalSteps ? "MOVES 1 \xC2\xB7 DIAGONALS TOO" : "MOVES 1 \xC2\xB7 NO DIAGONALS"));
            if (!p.bFaceDown && WarlokCore::GFavorableSteps > 1 && p.Element != WarlokCore::EElement::None) {
                const int tmod = WarlokCore::TerrainMod(p, WarlokCore::TerrainAt(duel_, p.X, p.Y));
                if (tmod > 0)
                    notes.push_back("ON " + upper(u8(FString(WarlokCore::TerrainName(WarlokCore::ElementHome(p.Element))))) + " NOW: +" +
                                    std::to_string(tmod) + " ATK/DEF & " + std::to_string(WarlokCore::GFavorableSteps) + " STEPS");
                else if (tmod < 0)
                    notes.push_back("ON " + upper(u8(FString(WarlokCore::TerrainName(WarlokCore::ElementHome(WarlokCore::ElementOpposed(p.Element)))))) +
                                    " NOW: " + std::to_string(tmod) + " ATK/DEF");
                else
                    notes.push_back("HOME: " + u8(WarlokCore::HomeTerrainHint(p.Element)) + " (" + std::to_string(WarlokCore::GFavorableSteps) +
                                    " STEPS) \xC2\xB7 WEAK: " + u8(WarlokCore::RivalTerrainHint(p.Element)));
            }
        }
        if (atk != p.BaseAtk || def != p.BaseDef) notes.push_back("PRINTED ATK " + std::to_string(p.BaseAtk) + "  DEF " + std::to_string(p.BaseDef));
        if (p.Bound > 0) notes.push_back("SPELLBOUND " + std::to_string(p.Bound) + " MORE TURN" + (p.Bound == 1 ? "" : "S"));
        if (p.PowerUp != 0) notes.push_back(std::string("POWERED ") + (p.PowerUp > 0 ? "+" : "") + std::to_string(p.PowerUp));
        d.fuse.clear();
        for (size_t i = 0; i < notes.size(); ++i) d.fuse += (i ? "\n" : "") + notes[i];
    } else if (p.Kind == WarlokCore::EPieceKind::Leader) {
        d.kind = std::string(whose) + " LEADER" + sep() + "CHIPS " + std::to_string(duel_.Players[p.Owner].LP);
        d.role = upper(role_word(p.Moves)) + " MOVES";
        d.fuse.clear();
    } else {
        d.fuse.clear();
    }
    return d;
}

// UWarlokXRDetailWidget (:491-628): the plaque (#0E0A08 at 0.96, radius 22, #C09852 rim at 0.9, 2.5 px; padding 34, 26,
// 34, 30) filling the width from the top; the name (PoppinsSemi 48, GoldHi), the kind (Poppins 28, Ash2), the suit's mark
// with ATK and DEF big, the 5 x 5 move grid with the role, the effect (Poppins 38, Ivory), the fusion line (PoppinsSemi
// 30, GoldHi). Lines wrap at 580 px.
void WarlokXrGame::paint_detail(ui::UiCanvas& c, const CardDetailInfo& d) {
    const int W = static_cast<int>(c.width());
    c.clear(Color::rgba(0, 0, 0, 0));
    auto wrap = [&](FontRole role, int px, float track, const std::string& text, float width) {
        std::vector<std::string> lines;
        size_t start = 0;
        while (start <= text.size()) {
            const size_t nl = text.find('\n', start);
            const std::string part = text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
            std::string cur;
            size_t i = 0;
            while (i <= part.size()) {
                size_t sp = part.find(' ', i);
                if (sp == std::string::npos) sp = part.size();
                const std::string word = part.substr(i, sp - i);
                const std::string trial = cur.empty() ? word : cur + " " + word;
                if (!cur.empty() && fonts_.measure_text_ex(role, px, trial, track) > width) { lines.push_back(cur); cur = word; }
                else cur = trial;
                i = sp + 1;
            }
            lines.push_back(cur);
            if (nl == std::string::npos) break;
            start = nl + 1;
        }
        return lines;
    };
    struct Item { ui::TextMask m; int x, y; Color col; };
    std::vector<Item> items;
    struct Cell { int x, y; Color col; };
    std::vector<Cell> cells;
    int suit_y = -1, suit_x = 0;
    const int x0 = 34;
    int y = 26;
    auto line = [&](FontRole role, int px, float track, const std::string& text, Color col, int gap) {
        if (text.empty()) return;
        y += gap;
        for (const auto& l : wrap(role, px, track, text, 580.0f)) {
            items.push_back({ fonts_.render_text_mask(role, px, l, track, 0), x0, y, col });
            y += items.back().m.h;
        }
    };
    line(FontRole::Body, 48, 1.5f, d.name, kGoldHi, 0);
    line(FontRole::PoppinsMed, 28, 0.5f, d.kind, kAsh2, 4);
    if (d.atk >= 0) {
        y += 14;
        const ui::TextMask wa = fonts_.render_text_mask(FontRole::Body, 32, "ATK", 1.5f, 0);
        const ui::TextMask wd = fonts_.render_text_mask(FontRole::Body, 32, "DEF", 1.5f, 0);
        const ui::TextMask na = fonts_.render_text_mask(FontRole::Body, 96, std::to_string(d.atk), 0.0f, 0);
        const ui::TextMask nd = fonts_.render_text_mask(FontRole::Body, 96, std::to_string(d.def), 0.0f, 0);
        const int row_h = std::max(108, na.h);
        int x = x0;
        if (d.suit >= 0) { suit_x = x; suit_y = y + (row_h - 108) / 2; x += 108 + 14; }
        const Color word = kAsh2;
        items.push_back({ wa, x, y + (row_h - wa.h) / 2 + 7, word }); x += wa.w + 10;
        items.push_back({ na, x, y + (row_h - na.h) / 2, kIvory }); x += na.w + 26;
        items.push_back({ wd, x, y + (row_h - wd.h) / 2 + 7, word }); x += wd.w + 10;
        items.push_back({ nd, x, y + (row_h - nd.h) / 2, kIvory });
        y += row_h + 4;
    } else {
        line(FontRole::Body, 50, 1.5f, d.stats, kIvory, 14);
    }
    if (d.grid) {
        y += 16;
        const int gy = y;
        for (int r = 0; r < 5; ++r) {
            for (int cc = 0; cc < 5; ++cc) {
                const glm::ivec2 off(cc - 2, 2 - r);   // row 0 is toward the rival
                const bool mid = off == glm::ivec2(0);
                const bool mv = std::find(d.move.begin(), d.move.end(), off) != d.move.end();
                cells.push_back({ x0 + 2 + cc * 26, gy + 2 + r * 26, mid ? kGoldHi : mv ? kTeal : kVoid2 });
            }
        }
        // the role beside the grid, wrapped at 410 px and centred on it
        const auto rl = wrap(FontRole::Body, 30, 1.0f, d.role, 410.0f);
        int th = 0;
        std::vector<ui::TextMask> rm;
        for (const auto& l : rl) { rm.push_back(fonts_.render_text_mask(FontRole::Body, 30, l, 1.0f, 0)); th += rm.back().h; }
        int ry = gy + (130 - th) / 2;
        for (auto& m : rm) { const int h = m.h; items.push_back({ std::move(m), x0 + 130 + 22, ry, kIvory }); ry += h; }
        y = gy + std::max(130, th);
    }
    line(FontRole::PoppinsMed, 38, 0.5f, d.body, kIvory, 16);
    line(FontRole::Body, 30, 1.5f, d.fuse, kGoldHi, 16);
    const int ph = std::min(static_cast<int>(c.height()) - 2, y + 30);
    if (&c == &detail_canvas_) detail_plate_px_ = ph;   // the words' plate, from the top: what steps clear of the signs
    c.fill_rounded_rect({ 0, 0, W, ph }, 22, Color::hex(0x0E0A08, static_cast<uint8_t>(0.96f * 255)));
    c.stroke_rounded_rect({ 0, 0, W, ph }, 22, 3, Color::hex(0xC09852, static_cast<uint8_t>(0.9f * 255)));
    if (suit_y >= 0) {
        static const char* icon[4] = { "ui_art/DS/ic_spade.png", "ui_art/DS/ic_heart.png", "ui_art/DS/ic_diamond.png", "ui_art/DS/ic_club.png" };
        const bool red = d.suit == 1 || d.suit == 2;
        const float tr = red ? 0xE0 / 255.0f : 0xE7 / 255.0f, tg = red ? 0x33 / 255.0f : 0xE7 / 255.0f, tb = red ? 0x3F / 255.0f : 0xE4 / 255.0f;
        c.draw_image_tinted({ suit_x, suit_y, 108, 108 }, fonts_.load_cpu_image(icon[std::clamp(d.suit, 0, 3)]), tr, tg, tb, 255, false);
    }
    for (const auto& cl : cells) c.fill_rect({ cl.x, cl.y, 22, 22 }, cl.col);
    for (const auto& it : items) c.draw_text_mask(it.m, it.x, it.y, it.col);
    c.commit();
}

// UpdateDetail (:2744-2830): the held card's (unless the square under it speaks), else a card the finger has rested on
// for 0.25 s; beside the card toward the middle of your view (with the fan up, on the side away from it), 7 cm out
// (11 beside a held card with the fan up), 1.5 cm up, 12 cm wide, facing your eye; easing in 180 ms and out 120 ms.
void WarlokXrGame::render_card_detail(float dt) {
    const auto& hand = duel_.Players[0].Hand;
    if (hovered_hand_idx_ >= 0 && hovered_hand_idx_ < hand.Num()) {
        const std::string id = ui::fstr_to_utf8(hand[hovered_hand_idx_].Id);
        if (id == detail_hover_id_) detail_hover_dwell_ += dt;
        else { detail_hover_id_ = id; detail_hover_dwell_ = 0.0f; }
    } else {
        detail_hover_id_.clear();
        detail_hover_dwell_ = 0.0f;
    }
    int idx = -1;
    bool held = false;
    // (a square that says why it won't take the card speaks too: carry_over_bx_, duel_plates.cpp)
    // (and over the open drawer, whose labels speak for what you stage: CH:2767, round 42)
    if (dragging_card_idx_ >= 0 && dragging_card_idx_ < hand.Num() && carry_target_kind(hovered_bx_, hovered_by_) < 0 && carry_over_bx_ < 0 &&
        !card_near_tray_) { idx = dragging_card_idx_; held = true; }
    else if (dragging_card_idx_ < 0 && hovered_hand_idx_ >= 0 && detail_hover_dwell_ >= 0.25f) idx = hovered_hand_idx_;
    const float goal = idx >= 0 ? 1.0f : 0.0f;
    detail_a_ = settings_.reduced_motion ? goal : detail_a_ + (goal - detail_a_) * (1.0f - std::exp(-4.6f * dt / (goal > 0.0f ? 0.18f : 0.12f)));
    if (idx < 0 && detail_a_ < 0.01f) { detail_a_ = 0.0f; detail_id_.clear(); return; }
    if (idx >= 0) {
        const std::string id = ui::fstr_to_utf8(hand[idx].Id);
        if (id != detail_id_) {
            paint_detail(detail_canvas_, detail_for_card(hand[idx], true));
            detail_id_ = id;
            // Its words are painted off the frame thread (ui/page_painter.h): the plaque shows nothing until they are in,
            // a frame or two of its 180 ms ease, never the card it showed before.
            detail_canvas_.hide_until_painted();
            if (handsim_mode_ || page_paints_wait_) detail_canvas_.finish_paint();   // the hand sim and the stills: at once
        }
    }
    if (detail_id_.empty()) return;
    int at = -1;
    for (int i = 0; i < hand.Num(); ++i) if (ui::fstr_to_utf8(hand[i].Id) == detail_id_) at = i;
    if (at < 0) return;
    WorldQuad card = hand_card_quad(at, hand.Num(), 0.0f, at == selected_hand_idx_);
    if (held) card.center = dragging_card_pos_ + glm::vec3(0.0f, 0.06f, 0.0f);
    const glm::vec3 eye = fan_eye_;
    glm::vec3 view_r = last_head_right_;   // the camera's right (Unreal: GetCamera()->GetRightVector())
    view_r.y = 0.0f;
    view_r = glm::length(view_r) > 1e-4f ? glm::normalize(view_r) : glm::vec3(1.0f, 0.0f, 0.0f);
    float side = glm::dot(card.center - eye, view_r) > 0.0f ? -1.0f : 1.0f;
    if (fan_in_hand_) side = glm::dot(fan_.pivot - eye, view_r) < 0.0f ? 1.0f : -1.0f;
    const float half = card.width * 0.5f;
    const float gap = (fan_in_hand_ && held) ? 0.11f : 0.07f;
    WorldQuad q;
    q.width = 0.12f;
    q.height = q.width * static_cast<float>(detail_canvas_.height()) / static_cast<float>(detail_canvas_.width());
    // the plaque's top-centre sits 1.5 cm over the card's centre line
    glm::vec3 top = card.center + view_r * side * (half + gap + q.width * 0.5f) + glm::vec3(0.0f, 0.015f, 0.0f);
    auto stand = [&](const glm::vec3& tp) {   // the panel standing at `tp`, facing the eye
        WorldQuad w = q;
        w.normal = glm::normalize(eye - tp);
        const glm::vec3 up = glm::vec3(0, 1, 0) - w.normal * w.normal.y;
        w.up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0, 0, -1);
        w.right = glm::normalize(glm::cross(w.up, w.normal));
        w.center = tp - w.up * 0.03f;
        return w;
    };
    // Clear of the signs near it (CH:2815-2899): the rival's chip sign (its name and number, one block) and the turn dial.
    // Where they meet in view the panel takes the smallest step that clears them all, out (away from the card, at most 10
    // cm) and down (at most half the panel), on a 1 cm grid, out first. Never up: the coach's plate is above the signs.
    {
        const glm::vec3 view_f = glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), view_r));
        auto angles = [&](const glm::vec3& p) {
            const glm::vec3 d = p - eye;
            return glm::vec2(std::atan2(glm::dot(d, view_r), std::max(5e-4f, glm::dot(d, view_f))),
                             std::atan2(d.y, glm::length(glm::vec2(glm::dot(d, view_r), glm::dot(d, view_f)))));
        };
        struct Block { float l = 1e9f, r = -1e9f, foot = 1e9f, top = -1e9f; };
        auto grow = [&](Block& b, const glm::vec3& p) {
            const glm::vec2 a = angles(p);
            b.l = std::min(b.l, a.x); b.r = std::max(b.r, a.x); b.foot = std::min(b.foot, a.y); b.top = std::max(b.top, a.y);
        };
        auto add_sign = [&](Block& b, const XrSign& sg) {
            if (!sg.ready || sg.unseen > 2 || sg.plate_w <= 0 || sg.plate_h <= 0 || sg.text.empty()) return;
            const glm::vec3 n = glm::normalize(eye - sg.at);
            glm::vec3 up = glm::vec3(0, 1, 0) - n * n.y;
            up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0, 0, -1);
            const float m_px = sg.wcm / 100.0f / static_cast<float>(sg.draw_w);
            const glm::vec3 rt = glm::normalize(glm::cross(up, n)) * (0.5f * sg.plate_w * m_px), hi = up * (0.5f * sg.plate_h * m_px);
            for (const glm::vec3& p : { sg.at - rt - hi, sg.at + rt - hi, sg.at - rt + hi, sg.at + rt + hi }) grow(b, p);
        };
        Block blocks[2];
        add_sign(blocks[0], sign_chip_num_[1]);
        add_sign(blocks[0], sign_chip_sub_[1]);
        add_sign(blocks[1], sign_dial_);
        const float gap_rad = glm::radians(0.8f);
        const float plate_h = q.height * std::clamp(static_cast<float>(detail_plate_px_) / std::max(1.0f, static_cast<float>(detail_canvas_.height())), 0.05f, 1.0f);
        auto clear_at = [&](const glm::vec3& tp) {
            const WorldQuad w = stand(tp);
            const glm::vec3 edge = w.center + w.up * (w.height * 0.5f), foot = edge - w.up * plate_h, sd = w.right * (w.width * 0.5f);
            Block me;
            for (const glm::vec3& p : { edge - sd, edge + sd, foot - sd, foot + sd }) grow(me, p);
            for (const Block& b : blocks) {
                if (b.l > b.r) continue;
                if (me.r > b.l - gap_rad && me.l < b.r + gap_rad && me.top > b.foot - gap_rad && me.foot < b.top + gap_rad) return false;
            }
            return true;
        };
        int best_out = 0, best_down = 0;
        if ((blocks[0].l < blocks[0].r || blocks[1].l < blocks[1].r) && !clear_at(top)) {
            const glm::vec3 out = view_r * side;   // away from the card
            const int max_out = 10, max_down = std::max(0, static_cast<int>(std::floor(q.height * 0.5f / 0.01f)));
            bool found = false;
            for (int total = 1; total <= max_out + max_down && !found; ++total) {
                for (int o = std::min(total, max_out); o >= 0 && !found; --o) {   // out first: it keeps the panel at the card's height
                    const int dn = total - o;
                    if (dn > max_down) break;
                    if (clear_at(top + out * (o * 0.01f) - glm::vec3(0.0f, dn * 0.01f, 0.0f))) { best_out = o; best_down = dn; found = true; }
                }
            }
            if (!found) best_down = max_down;   // nothing clears them all: as far down as it may go
            top += out * (best_out * 0.01f) - glm::vec3(0.0f, best_down * 0.01f, 0.0f);
        }
        const std::string moved = best_out + best_down > 0 ? detail_id_ : std::string();
        if (moved != detail_moved_id_) {
            detail_moved_id_ = moved;
            if (!moved.empty()) WARLOK_LOG_INFO("WARLOK_XRHAND details clear of the signs: %s, %d cm out, %d cm down", moved.c_str(), best_out, best_down);
        }
    }
    // Its place beside the card eases over about 100 ms when it changes (the step round a sign, the wider gap once the card
    // leaves the fan), while the card's own motion is followed exactly. A new card's panel, or reduced motion: at once.
    {
        const glm::vec3 want = top - card.center;
        if (detail_dodge_id_ != detail_id_ || settings_.reduced_motion) detail_dodge_ = want;
        else detail_dodge_ += (want - detail_dodge_) * std::clamp(dt * 14.0f, 0.0f, 1.0f);   // VInterpTo(.., 14)
        detail_dodge_id_ = detail_id_;
        top = card.center + detail_dodge_;
    }
    q = stand(top);
    if (std::getenv("WARLOK_DEBUG_FAN")) {
        WARLOK_LOG_INFO("detail: idx %d id %s a %.2f at (%.3f %.3f %.3f) card (%.3f %.3f %.3f) side %.0f tex %u", idx, detail_id_.c_str(), detail_a_,
                        q.center.x, q.center.y, q.center.z, card.center.x, card.center.y, card.center.z, side, static_cast<unsigned>(detail_canvas_.texture_id()));
    }
    render::FxQuadDraw fd;
    fd.model = q.model_matrix();
    fd.main_tex = detail_canvas_.texture_id();
    fd.mode = render::kFxUiQuad;
    fd.color = glm::vec4(1.0f, 1.0f, 1.0f, detail_a_);
    renderer_->submit_fx_quad(fd);
}

// Inspect (:2990-3061): opened where you look, 40 cm out along your gaze's heading with its pitch held to -38..-12 deg,
// and fixed there.
void WarlokXrGame::place_inspect() {
    const glm::vec3 eye = fan_eye_;
    glm::vec3 fwd = last_head_forward_;
    const float yaw = std::atan2(fwd.x, -fwd.z);
    // Raised (a piece of yours in the hand, playtest 10): 12 degrees down whatever the gaze, so its foot clears the board's
    // far edge (:3041-3049).
    const float pitch = (inspect_raised_ && !inspect_piece_id_.empty())
                            ? glm::radians(-12.0f)
                            : std::clamp(std::asin(std::clamp(fwd.y, -1.0f, 1.0f)), glm::radians(-38.0f), glm::radians(-12.0f));
    const glm::vec3 dir(std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch));
    inspect_at_ = eye + dir * 0.40f;
    inspect_right_ = glm::normalize(glm::vec3(std::cos(yaw), 0.0f, std::sin(yaw)));
}

// Inspect (CH:2990-3061): a board piece's card and details open in the air, fixed where you looked; a piece of yours in the
// hand opens raised. Null puts it away. It is no page: nothing on it is pressed, and the duel goes on under it.
void WarlokXrGame::inspect_piece(const WarlokCore::FPiece* p, bool raised) {
    if (!p) {
        if (duel_inspect()) {
            WARLOK_LOG_INFO("WARLOK_XRHAND inspect off");
            inspect_active_ = false;   // its piece's id stays while it fades out (update_duel_inspect)
        }
        return;
    }
    const std::string pid = u8(p->Id);
    if (!inspecting(pid) || inspect_raised_ != raised) {
        inspect_active_ = true;
        inspect_piece_id_ = pid;
        inspect_raised_ = raised;
        inspect_extra_line_.clear();
        inspect_key_.clear();
        place_inspect();                  // this frame's head; and again from the next frame's, as the lid's does
        inspect_place_pending_ = true;
        WARLOK_LOG_INFO("WARLOK_XRHAND inspect %s '%s' at (%d,%d)%s%s", pid.c_str(), u8(p->Name).c_str(), p->X, p->Y,
                        WarlokCore::IsHiddenFrom(*p, 0) ? " (face-down)" : "", raised ? " (carried: raised)" : "");
        if (xr_session_) xr_session_->trigger_haptic(pick_hand(), 0.25f, 40.0f);   // Pulse(PickHand(), 0.25, 0.04)
    }
    update_duel_inspect(0.0f);
}

// UpdateInspect (CH:3063-3128): it follows its piece (stats, face, stance: a change repaints the details once), and goes
// when the piece leaves the board, the duel leaves the screen, or a card is picked up (BeginHold, CH:1747). It comes in over
// 140 ms and goes over 120 ms (Unreal's pops).
void WarlokXrGame::update_duel_inspect(float dt) {
    if (inspect_piece_id_.empty()) { inspect_a_ = 0.0f; return; }   // none, or the lid's own inspect (a page)
    if (screen_ != XrScreen::Duel) {                                // the duel is off screen
        if (inspect_active_) inspect_active_ = false;
        inspect_piece_id_.clear();
        inspect_key_.clear();
        inspect_a_ = 0.0f;
        return;
    }
    if (inspect_active_) {
        const auto* p = WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(inspect_piece_id_));
        if (!p || dragging_card_idx_ >= 0 || dragging_bundle_) {
            inspect_piece(nullptr, false);
        } else {
            const bool hidden = WarlokCore::IsHiddenFrom(*p, 0);
            char key[160];
            std::snprintf(key, sizeof(key), "%s|%d|%d|%d|%d|%d|%d", inspect_piece_id_.c_str(), WarlokCore::EffectiveAtk(duel_, *p),
                          WarlokCore::EffectiveDef(duel_, *p), hidden ? 1 : 0, static_cast<int>(p->Stance), p->Bound,
                          p->Kind == WarlokCore::EPieceKind::Leader ? duel_.Players[p->Owner].LP : 0);
            if (inspect_key_ != key) {
                inspect_key_ = key;
                inspect_card_ = p->bHasCard ? p->Card : WarlokCore::FCard{};
                inspect_face_down_ = hidden;
                inspect_dirty_ = true;
            }
        }
    }
    const bool on = inspect_active_;
    if (settings_.reduced_motion) inspect_a_ = on ? 1.0f : 0.0f;
    else inspect_a_ = std::clamp(inspect_a_ + (on ? dt / 0.14f : -dt / 0.12f), 0.0f, 1.0f);
    if (!on && inspect_a_ <= 0.0f) {   // gone
        inspect_piece_id_.clear();
        inspect_key_.clear();
    }
}

// UpdateInspect (:3063-3128): the face 15.18 cm wide (the 774-px widget x 1.6) left of the point, the details 15 cm wide
// right of it, both turned to the eye. A duel piece's: at 0.75 size while it is in the hand, with the piece's own face (a
// fusion's, a leader's: FaceFromPiece), coming in fast and landing soft.
void WarlokXrGame::render_inspect() {
    const bool duel = !inspect_piece_id_.empty();
    if (duel ? inspect_a_ <= 0.004f : !inspect_active_) return;
    const float shown = duel ? 1.0f - std::pow(1.0f - inspect_a_, 3.0f) : 1.0f;   // cubic out
    const float sz = (duel && inspect_raised_ ? 0.75f : 1.0f) * (0.94f + 0.06f * shown);
    render::TextureId face_tex = card_faces_.get_card_face(inspect_card_);
    if (duel) {
        if (const auto* p = WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(inspect_piece_id_))) {
            render::TextureId own = render::kInvalidTexture;
            if (p->Kind == WarlokCore::EPieceKind::Leader) own = card_faces_.face_if_ready(leader_face_spec(p->Owner, 0, 0).key);
            else if (p->bFusion && p->FusionCards.Num() >= 2) own = card_faces_.get_fusion_face(p->FusionCards);
            if (own != render::kInvalidTexture) face_tex = own;
            inspect_face_tex_ = face_tex;
        } else if (inspect_face_tex_ != render::kInvalidTexture) {
            face_tex = inspect_face_tex_;   // its piece has gone: the face it had, while it fades
        }
    }
    const glm::vec3 eye = fan_eye_;
    auto facing = [&](const glm::vec3& c, float w, float h) {
        WorldQuad q;
        q.center = c;
        q.normal = glm::normalize(eye - c);
        glm::vec3 up = glm::vec3(0, 1, 0) - q.normal * q.normal.y;
        q.up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0, 0, -1);
        q.right = glm::normalize(glm::cross(q.up, q.normal));
        q.width = w;
        q.height = h;
        return q;
    };
    // FullWcm x 1.6 x Sz wide, its centre half that plus 0.6 cm left of the point; the details 15 x Sz cm wide, 7.5 x Sz + 0.6
    // cm right of it (:3103-3110).
    const float fw = 0.094905f * 1.6f * sz;
    WorldQuad face = facing(inspect_at_ - inspect_right_ * (fw * 0.5f + 0.006f), fw * 734.0f / 774.0f, fw * 1024.0f / 774.0f);
    draw_card_3d(face, face_tex, inspect_face_down_, shown);
    const float dw = 0.15f * sz;
    const float dh = dw * static_cast<float>(inspect_canvas_.height()) / static_cast<float>(inspect_canvas_.width());
    WorldQuad det = facing(inspect_at_ + inspect_right_ * (dw * 0.5f + 0.006f), dw, dh);
    render::FxQuadDraw fd;
    fd.model = det.model_matrix();
    fd.main_tex = inspect_canvas_.texture_id();
    fd.mode = render::kFxUiQuad;
    fd.color = glm::vec4(1.0f, 1.0f, 1.0f, shown);
    renderer_->submit_fx_quad(fd);
}

// A still's hands: tracked, bare (no controller), the fingertip and the pinch point where the still puts them.
void WarlokXrGame::pose_capture_hands(xr::XrFrameInput& in) const {
    for (int h = 0; h < 2; ++h) {
        const CaptureHand& c = capture_hand_[h];
        if (!c.on) continue;
        in.pointer_rays = false;   // a headset's hands: no desktop pointer
        xr::HandState hs{};
        if (c.gone) { in.hands[h] = hs; continue; }
        hs.tracked = true;
        hs.is_hand_tracking = true;
        hs.joints_valid = false;
        hs.index_tip = hs.pinch_pos = c.tip;
        hs.palm_pos = c.tip + glm::vec3(0.0f, 0.02f, 0.07f);
        hs.aim_origin = hs.palm_pos;
        hs.aim_dir = glm::normalize(c.tip - in.head.pos + glm::vec3(0.0f, 0.0f, -1e-4f));
        hs.pinch_down = c.pinch;
        hs.pinch_strength = c.pinch ? 1.0f : 0.0f;
        in.hands[h] = hs;
    }
}

// Stills of the duel's smaller signs and marks, each with the table set for it (the duel isn't played on).
void WarlokXrGame::misc_for_capture(int which) {
    drawer_for_capture(which != 0);   // the duel, a fusion in your hand; which 0: the drawer out with it in the beds
    dragging_card_idx_ = -1;
    dragging_bundle_ = false;
    dragging_piece_id_.clear();
    selected_piece_id_.clear();
    rails_active_ = false;
    duel_.Players[0].bCardPlayed = false;
    const auto& hand = duel_.Players[0].Hand;
    const int ph = pick_hand(), fh = fan_hand();
    auto hold_card = [&](int idx, const glm::vec3& pinch_at, bool face_down) {
        dragging_card_idx_ = idx;
        dragging_bundle_ = false;
        card_hand_ = ph;
        place_face_down_ = face_down;
        place_def_ = false;
        palm_away_t_ = 99.0f;
        dragging_card_pos_ = pinch_at;
        capture_hand_[ph] = { true, pinch_at, true };
    };
    auto free_number = [&]() {
        for (int32 i = 0; i < hand.Num(); ++i) if (WarlokCore::IsNumber(hand[i]) && staged_slot(hand[i].Id) < 0) return static_cast<int>(i);
        return -1;
    };
    if (which == 0) {
        // a third card held over the next free bed: that bed's glow is at its brightest, the staged ones' dim
        const int idx = free_number();
        const int bed = std::min(static_cast<int>(drawer_card_ids_.size()), 4);
        if (idx >= 0) hold_card(idx, bed_card_quad(bed).center + glm::vec3(0.0f, 0.03f, 0.0f), false);
        return;
    }
    drawer_card_ids_.clear();
    drawer_open_ = false;
    drawer_slide_ = 0.0f;
    if (which == 1) {         // the callout over the fan: nothing held, your play still to make, the fan lying on its pad
        capture_hand_[fh].on = capture_hand_[fh].gone = true;
        fan_in_hand_ = false;
        return;
    }
    if (which == 2) {
        // a Queen held face-up over the board: the 3 x 3 her terrain would take, framed in its colour
        int idx = -1;
        for (int32 i = 0; i < hand.Num(); ++i) if (hand[i].Rank == 12) idx = i;
        if (idx < 0 && hand.Num() > 0) { idx = hand.Num() - 1; duel_.Players[0].Hand[idx].Rank = 12; }
        if (idx >= 0) hold_card(idx, card_hold_over_square(4, 2, 0.10f), false);
        return;
    }
    if (which == 3) {
        // a card held up by the rival's chip sign: its details step out and down, clear of the sign
        // (a third of the way from the eye to the sign and 20 cm to its left, short of the board: the panel beside the card
        // would stand on the sign)
        const int idx = free_number();
        const glm::vec3 sign = glm::length(sign_chip_num_[1].at) > 0.01f ? sign_chip_num_[1].at : board_square_world(3, 6, 0.20f);
        glm::vec3 view_r = last_head_right_;
        view_r.y = 0.0f;
        view_r = glm::length(view_r) > 1e-4f ? glm::normalize(view_r) : glm::vec3(1.0f, 0.0f, 0.0f);
        if (idx >= 0) hold_card(idx, fan_eye_ + (sign - fan_eye_) * 0.35f - view_r * 0.20f - glm::vec3(0.0f, 0.07f, 0.0f), false);
        return;
    }
    if (which == 4) {
        // a monster held over the summon square behind your leader: the leader, in the sight line, ducks out of the way
        const int idx = free_number();
        const auto* lead = WarlokCore::LeaderOf(duel_, 0);
        int tx = -1, ty = -1;
        if (lead) {
            for (const auto& q : WarlokCore::SummonSquares(duel_, 0)) {
                if (q.X == lead->X && q.Y == lead->Y + 1 && !WarlokCore::PieceAt(duel_, q.X, q.Y)) { tx = q.X; ty = q.Y; }
            }
        }
        if (idx >= 0 && tx >= 0) hold_card(idx, card_hold_over_square(tx, ty, 0.16f), false);
        return;
    }
    if (which == 5) {
        // the beads: the pick hand at your leader (gold: it can take it), the other hand in the air (ivory)
        const auto* lead = WarlokCore::LeaderOf(duel_, 0);
        capture_hand_[ph] = { true, (lead ? board_square_world(lead->X, lead->Y, 0.0f) : table_origin()) + glm::vec3(0.035f, 0.05f, 0.03f), false };
        capture_hand_[fh] = { true, table_origin() + glm::vec3(-0.14f * side_sign(), 0.05f, 0.24f), false };
        return;
    }
}

} // namespace warlok::game
