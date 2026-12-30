// The plates a duel's events raise in Unreal's XR (2026-12-04; docs/UNREAL_PLAY_SPEC.md 1.6, 2.8, 3.5, 3.6): the arrival
// plate over a piece as it lands, the fusion's reveal plate, a spell's cast card held out where you look with its result
// line and reveal plate, and the tag over the piece your hand is at.

#include "game/warlok_xr_game.h"
#include "WarlokPlays.h"
#include "WarlokArtMap.h"
#include "game/ue_space.h"
#include "core/log.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace warlok::game {

namespace {

const ui::Color kGoldHi = ui::Color::hex(0xF0D890);
const ui::Color kRedHi = ui::Color::hex(0xE0454B);
const ui::Color kAsh2 = ui::Color::hex(0xB8B8B4);
constexpr float kTable = 14.0f / 2030.0f;   // metres in a table cm x 100 (14 uu)

std::string upper(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
std::string u8(const FString& s) { return ui::fstr_to_utf8(s); }

} // namespace

void WarlokXrGame::add_pillar(int x, int y, const glm::vec3& col, float h, float delay) {
    Pillar pl;
    pl.ue = glm::vec3((x - 3) * 116.0f, (y - 3) * 116.0f, 12.5f);
    pl.col = col;
    pl.h = h;
    pl.t = -delay;
    pillars_.push_back(pl);
}

void WarlokXrGame::plates_on_event(const WarlokCore::FEvent& ev) {
    using K = WarlokCore::EEventKind;
    const auto* p = ev.PieceId.IsEmpty() ? nullptr : WarlokCore::FindPiece(duel_, ev.PieceId);
    // The pillars (GM:1120-1146, 1171-1262, 1341-1439): a summon's in its team colour (h 5) or violet for a set (h 2.5); a
    // fusion's two (h 9 after 1.35 s, h 5 after 1.5 s); a spell's over the piece it touched (h 4).
    if (ev.Kind == K::Summon && p) {
        const bool set = p->bFaceDown || WarlokCore::IsSetCard(*p);
        add_pillar(p->X, p->Y, set ? glm::vec3(0.55f, 0.32f, 0.85f) : (p->Owner == 0 ? glm::vec3(0.42f, 0.82f, 1.0f) : glm::vec3(1.0f, 0.34f, 0.30f)),
                   set ? 2.5f : 5.0f);
    } else if (ev.Kind == K::Fusion && p) {
        add_pillar(p->X, p->Y, glm::vec3(0.75f, 1.0f, 1.0f), 9.0f, 1.35f);
        add_pillar(p->X, p->Y, glm::vec3(0.2f, 0.95f, 0.85f), 5.0f, 1.5f);
        spawn_fusion_slam(*p);
    } else if (ev.Kind == K::Spell) {
        const auto* tp = WarlokCore::FindPiece(duel_, ev.TargetId.IsEmpty() ? ev.PieceId : ev.TargetId);
        if (tp) add_pillar(tp->X, tp->Y, ev.bNoEffect ? glm::vec3(0.6f) : glm::vec3(1.0f, 0.78f, 0.36f), 4.0f);
    }
    if (ev.Kind == K::Summon && p && p->Kind != WarlokCore::EPieceKind::Leader) {
        // The arrival plate (DC:1966-2047): NAME over ATK a · DEF d (+ HOME!); face-down, what each side may know.
        std::string t;
        if (p->bFaceDown || WarlokCore::IsSetCard(*p)) {
            t = p->Owner == 0 ? "SET FACE-DOWN\nTHE RIVAL CAN'T SEE IT" : "A FACE-DOWN CARD\n" + upper(u8(WarlokCore::HiddenCardKind()));
        } else {
            t = upper(u8(p->Name)) + "\nATK " + std::to_string(WarlokCore::EffectiveAtk(duel_, *p)) + "  \xC2\xB7  DEF " +
                std::to_string(WarlokCore::EffectiveDef(duel_, *p));
            const int tm = WarlokCore::TerrainMod(*p, WarlokCore::TerrainAt(duel_, p->X, p->Y));
            if (tm > 0) t += "  \xC2\xB7  +" + std::to_string(tm) + " HOME!";
        }
        arrive_ = {};
        arrive_.active = true;
        arrive_.text = t;
        arrive_.piece_id = u8(p->Id);
        arrive_.col = p->Owner == 0 ? kGoldHi : kRedHi;
        arrive_.hold = 1.7f;
    } else if (ev.Kind == K::Fusion && p) {
        // The fusion's reveal plate over the new piece (+75 uu), 2.8 s (GM:1171-1262).
        const bool rival = p->Owner != 0;
        std::string t = std::string(rival ? "RIVAL  \xC2\xB7  " : "") + upper(u8(WarlokCore::HandName(ev.Hand))) + " FUSION\n";
        if (rival && p->bFaceDown) t += "A FACE-DOWN MONSTER";
        else {
            t += upper(u8(p->Name)) + "\nATK " + std::to_string(WarlokCore::EffectiveAtk(duel_, *p)) + "  DEF " + std::to_string(WarlokCore::EffectiveDef(duel_, *p));
            const std::string burst = upper(u8(WarlokCore::FusionBurstText(ev.Hand)));
            if (!burst.empty()) t += "\n" + burst;
        }
        reveal_ = {};
        reveal_.active = true;
        reveal_.text = t;
        reveal_.piece_id = u8(p->Id);
        reveal_.col = kGoldHi;
        reveal_.hold = 2.8f;
        reveal_.lift_m = 75.0f / 2030.0f;
    } else if (ev.Kind == K::Spell) {
        // The cast card (DC:1010-1083): the card 52 table cm out along your gaze (pitch 8..38 degrees down), its line under
        // it; and the reveal plate over the first touched square, 2.4 s (GM:1341-1439).
        spell_ = {};
        spell_.active = true;
        spell_.card = ev.Card;
        spell_.line = upper(u8(ev.Text));
        spell_.col = ev.bNoEffect ? kAsh2 : ui::Color::hex(0xFFC75C);
        const glm::vec3 f = last_head_forward_;
        const float yaw = std::atan2(f.x, -f.z);
        const float pitch = std::clamp(std::asin(std::clamp(f.y, -1.0f, 1.0f)), glm::radians(-38.0f), glm::radians(-8.0f));
        spell_.at = fan_eye_ + glm::vec3(std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)) * (52.0f * kTable);
        reveal_ = {};
        reveal_.active = true;
        reveal_.text = upper(u8(WarlokCore::CardLabel(ev.Card))) + " " + upper(u8(WarlokCore::RoyalCardName(ev.Card))) +
                       (spell_.line.empty() ? std::string() : "\n" + spell_.line);
        reveal_.piece_id = ev.TargetId.IsEmpty() ? u8(ev.PieceId) : u8(ev.TargetId);
        reveal_.col = kGoldHi;
        reveal_.hold = 2.4f;
        reveal_.lift_m = 75.0f / 2030.0f;
    }
}

// A card's art as the cooker writes it (WarlokArt::CardTexturePath: /Game/... -> textures/....png).
std::string card_art_path(const WarlokCore::FCard& card) {
    std::string s = u8(WarlokArt::CardTexturePath(card));
    if (s.rfind("/Game/", 0) != 0) return std::string();
    s = s.substr(6);
    if (const size_t dot = s.find('.'); dot != std::string::npos) s = s.substr(0, dot);
    return "textures/" + s + ".png";
}

void WarlokXrGame::spawn_fusion_slam(const WarlokCore::FPiece& result) {
    // The fused cards: the ones its owner held before and doesn't now.
    std::vector<WarlokCore::FCard> cards;
    const int owner = std::clamp(static_cast<int>(result.Owner), 0, 1);
    for (const auto& c : prev_duel_.Players[owner].Hand) {
        bool kept = false;
        for (const auto& n : duel_.Players[owner].Hand) kept = kept || n.Id == c.Id;
        if (!kept) cards.push_back(c);
    }
    if (cards.empty() || settings_.reduced_motion) return;
    // The target: mid-figure over the square (40 uu x FigureK, 1.5 / 1.2), in Unreal's world (the board as it stands now).
    const glm::vec3 to = glm::vec3(board_ue() * glm::vec4((result.X - 3) * 116.0f, (result.Y - 3) * 116.0f, 12.5f + 40.0f * 1.25f, 1.0f));
    const int n = static_cast<int>(cards.size());
    for (int i = 0; i < n; ++i) {
        SlamCard sc;
        // The art the card's face was made from is already decoded (the face cache's CPU image): only its upload is new.
        const std::string path = card_art_path(cards[i]);
        auto cached = slam_art_.find(path);
        if (cached == slam_art_.end()) {
            const ui::CpuImage* img = path.empty() ? nullptr : fonts_.load_cpu_image(path);
            const render::TextureId id = img && !img->rgba.empty()
                ? tex_mgr_->upload_image(img->rgba.data(), static_cast<uint32_t>(img->w), static_cast<uint32_t>(img->h))
                : card_faces_.get_card_face(cards[i]);
            cached = slam_art_.emplace(path, id).first;
        }
        sc.art = cached->second;
        const float spread = (static_cast<float>(i) - 0.5f * (n - 1)) * 120.0f;
        sc.from = to + glm::vec3(spread, -60.0f, 220.0f);
        sc.to = to;
        slam_.push_back(sc);
    }
    slam_piece_ = u8(result.Id);
    add_pillar(result.X, result.Y, glm::vec3(1.0f, 0.85f, 0.4f), 9.0f, 0.45f);
}

void WarlokXrGame::render_slam(float dt) {
    if (slam_.empty()) return;
    const glm::mat4 w = set_place() * ue::to_engine();
    const glm::mat3 r(w);
    const glm::vec3 toward_you = glm::normalize(r * glm::vec3(0.0f, -1.0f, 0.0f)), up = glm::normalize(r * glm::vec3(0.0f, 0.0f, 1.0f));
    const float k = glm::length(r * glm::vec3(1.0f, 0.0f, 0.0f));   // engine metres in a uu
    bool landed = false;
    for (auto it = slam_.begin(); it != slam_.end();) {
        it->age += dt;
        const float t = std::clamp(it->age / 0.45f, 0.0f, 1.0f), e = 1.0f - (1.0f - t) * (1.0f - t);
        if (t >= 1.0f) { it = slam_.erase(it); landed = true; continue; }
        // The card: a cube 0.62 x 0.02 x 0.88 (62 x 88 uu, its face toward you) shrinking to 0.5 x 0.7, unlit art.
        WorldQuad q;
        q.center = glm::vec3(w * glm::vec4(glm::mix(it->from, it->to, e), 1.0f));
        q.normal = toward_you;
        q.up = up;
        q.right = glm::normalize(glm::cross(q.up, q.normal));
        q.width = glm::mix(62.0f, 50.0f, e) * k;
        q.height = glm::mix(88.0f, 70.0f, e) * k;
        render::FxQuadDraw d;
        d.model = q.model_matrix();
        d.main_tex = it->art;
        d.mode = render::kFxUiQuad;
        d.color = glm::vec4(1.0f);
        renderer_->submit_fx_quad(d);
        ++it;
    }
    if (landed && slam_.empty() && !slam_piece_.empty()) {
        // The monster shows as the slam lands, with its combat flash.
        if (auto pv = piece_vis_.find(slam_piece_); pv != piece_vis_.end()) pv->second.flash_timer = 0.34f;
        slam_piece_.clear();
    }
}

void WarlokXrGame::render_plates(float dt) {
    render_slam(dt);
    // A timed plate over its piece: in 0.18 s (cubic), held, out 0.3 s.
    auto timed = [&](TimedPlate& tp, XrSign& sign, bool arrival) {
        if (!tp.active) return;
        tp.t += dt;
        const float total = 0.18f + tp.hold + 0.3f;
        if (tp.t >= total) { tp.active = false; return; }
        const float e = 1.0f - std::pow(1.0f - std::clamp(tp.t / 0.18f, 0.0f, 1.0f), 3.0f);
        const float a = std::min(e, std::clamp((total - tp.t) / 0.3f, 0.0f, 1.0f));
        glm::vec3 at = board_square_world(3, 3, 0.0f);
        float fig_top = 0.0f;
        if (auto it = piece_vis_.find(tp.piece_id); it != piece_vis_.end()) {
            at = it->second.pos;
            fig_top = it->second.scale_cm * it->second.fig_scale / 2030.0f;   // the figure's height (uu at 1.8) in metres
        }
        const float lift = arrival ? std::max((18.0f - 2.0f * (1.0f - e)) * kTable, fig_top + 0.02f) : std::max(tp.lift_m, fig_top + 0.03f);
        paint_sign(sign, tp.text, tp.col);
        draw_sign(sign, at + glm::vec3(0.0f, lift, 0.0f), a);
    };
    if (!battle_.active) timed(arrive_, sign_arrive_, true);
    timed(reveal_, sign_reveal_, false);

    // The cast card: in 0.22 s (scale 0.82 -> 1, cubic), held 2.6 s, out 0.25 s (shrinking to 0.6, rising 4 table cm);
    // the line under it in the effect's colour, gone at half the fade-out.
    if (spell_.active) {
        spell_.t += dt;
        const float t = spell_.t, in = 0.22f, hold = 2.6f, out = 0.25f;
        if (t >= in + hold + out) spell_.active = false;
        else {
            float scale = 1.0f, rise = 0.0f, a = 1.0f;
            if (t < in) { const float e = 1.0f - std::pow(1.0f - t / in, 3.0f); scale = glm::mix(0.82f, 1.0f, e); a = e; }
            else if (t > in + hold) { const float u = (t - in - hold) / out; scale = glm::mix(1.0f, 0.6f, u); rise = 4.0f * u; a = 1.0f - u; }
            WorldQuad q;
            q.center = spell_.at + glm::vec3(0.0f, rise * kTable, 0.0f);
            q.normal = glm::normalize(fan_eye_ - q.center);
            glm::vec3 up = glm::vec3(0, 1, 0) - q.normal * q.normal.y;
            q.up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0, 0, -1);
            q.right = glm::normalize(glm::cross(q.up, q.normal));
            q.width = 14.0f * kTable * scale;
            q.height = q.width * 1024.0f / 734.0f;
            draw_card_3d(q, card_faces_.get_card_face(spell_.card), false, a);
            if (!spell_.line.empty() && t < in + hold + out * 0.5f) {
                paint_sign(sign_spell_, spell_.line, spell_.col);
                draw_sign(sign_spell_, q.center - q.up * (q.height * 0.5f + 0.025f), a);
            }
        }
    }

    // Pillars: rising over 0.7 s (quad ease-out), then fading 0.3 s.
    {
        const glm::mat4 place = set_place();
        const glm::mat4 bue = board_ue();
        for (auto it = pillars_.begin(); it != pillars_.end();) {
            it->t += dt;
            if (it->t >= 1.0f) { it = pillars_.erase(it); continue; }
            if (it->t >= 0.0f) {
                const float u = std::clamp(it->t / 0.7f, 0.0f, 1.0f), e = 1.0f - (1.0f - u) * (1.0f - u);
                const float w = glm::mix(0.9f, 0.05f, e) * 100.0f, hz = glm::mix(0.05f, it->h, e) * 100.0f;
                const float a = std::clamp((1.0f - it->t) / 0.3f, 0.0f, 1.0f) * 0.8f;
                render::DrawItem d;
                d.mesh = mesh_mgr_->unit_cylinder();
                d.model = ue::model(place, bue * ue::trs(it->ue + glm::vec3(0.0f, 0.0f, hz * 0.5f), glm::mat4(1.0f), glm::vec3(w, w, hz) / 100.0f));
                d.mode = render::kMatUnlit;
                d.base_color = glm::vec4(it->col, a);
                d.rim_color = it->col;
                d.rim_strength = 1.4f;
                d.transparent = true;
                renderer_->submit_mesh(d);
            }
            ++it;
        }
    }

    // The target label over the square a held card is aimed at (CH:2182-2350): the play's words (DescribePlay) and LET GO
    // TO PLAY in GoldHi (a fusion's in Phos), 13 cm over the tile and 3 cm toward you; a square it can't take says why in
    // RedHi. And the hint line over the held card (CH:2482-2660).
    if (dragging_card_idx_ >= 0 || dragging_bundle_) {
        WarlokCore::FAction act;
        bool fuse = false;
        const bool over = hovered_bx_ >= 0 && carry_action(hovered_bx_, hovered_by_, act, &fuse);
        if (over) {
            const auto res = WarlokCore::ApplyAction(duel_, act);
            std::string t, rail_why;
            ui::Color col = kGoldHi;
            if (duel_.Current != 0) { t = "RIVAL'S TURN"; col = kRedHi; }
            else if (!res.Ok()) { t = upper(u8(res.Error)); col = kRedHi; }
            else if (rail_refuses_drop(hovered_bx_, hovered_by_, act, &rail_why)) { t = rail_why; col = kRedHi; }   // a controller's ray on it
            else {
                t = upper(u8(WarlokCore::DescribePlay(res, act))) + "\nLET GO TO PLAY";
                if (fuse) col = ui::Color::hex(0x39FF88);
            }
            glm::vec3 at = board_square_world(hovered_bx_, hovered_by_, 0.13f);
            at += glm::normalize(fan_eye_ - at) * 0.03f;
            paint_sign(sign_target_, t, col);
            draw_sign(sign_target_, at, 1.0f);
        } else {
            // Over a square that won't take it: why, in red, before you let go (CH:2240-2248). On rails that is every square
            // but the lesson's own, and the lesson's own until the card is the lesson's play (RailFilterPlays, RL:849-874).
            if (carry_over_bx_ >= 0) {
                const std::string why = carry_refusal(carry_over_bx_, carry_over_by_);
                if (!why.empty()) {
                    glm::vec3 at = board_square_world(carry_over_bx_, carry_over_by_, 0.13f);
                    at += glm::normalize(fan_eye_ - at) * 0.03f;
                    paint_sign(sign_target_, why, kRedHi);
                    draw_sign(sign_target_, at, 1.0f);
                }
            }
            std::string h;
            ui::Color col = kGoldHi;
            // the card in question: the one held, or the drawer's lone card in the hand (One, CH:2495)
            const WarlokCore::FCard* card = dragging_card_idx_ >= 0 ? &duel_.Players[0].Hand[dragging_card_idx_] : nullptr;
            if (!card && dragging_bundle_ && drawer_card_ids_.size() == 1) {
                for (const auto& c : duel_.Players[0].Hand) if (u8(c.Id) == drawer_card_ids_[0]) card = &c;
            }
            const WarlokCore::ERailLesson lesson = rail_step().Lesson;
            bool rail_hint = false;
            const bool show_hints = helper_text_on() && !rails_on();
            if (duel_.Current != 0) { h = upper(u8(FString(WarlokRun::CurrentNode(run_).RivalName))) + "'S TURN: WAIT FOR YOURS"; col = kRedHi; }
            else if (!WarlokCore::CanPlayCard(duel_) && !(card && WarlokCore::IsFreePlay(*card))) {
                h = WarlokCore::GSpellsFree ? "ONE MONSTER A TURN: PLAYED" : "ONE CARD A TURN: PLAYED";
                col = kRedHi;
            }
            // The face-down and face-up lessons say the turn of the hand they still need (CH:2523-2532).
            else if (WarlokCore::GAllowFaceDown && card && lesson == WarlokCore::ERailLesson::SummonFaceDown && !place_face_down_) { h = "TURN YOUR HAND OVER TO PLAY FACE-DOWN"; rail_hint = true; }
            else if (WarlokCore::GAllowFaceDown && card && lesson == WarlokCore::ERailLesson::Summon && place_face_down_) { h = "TURN YOUR HAND OVER TO PLAY FACE-UP"; rail_hint = true; }
            else if (!show_hints) {
                // During the guided tutorial or after the first game, keep routine stance/control hints silent.
            }
            // By the fan: let go, it goes back into the hand (bBackToHand, CH:2509), in ivory.
            else if (card_back_zone_) { h = "LET GO: BACK INTO YOUR HAND"; col = ui::Color::hex(0xF2E8D0); }
            else if (card && WarlokCore::IsTrapCard(*card)) h = "TRAP: SET FACE-DOWN NEXT TO YOUR LEADER";
            else if (card && WarlokCore::IsSpellCard(*card)) {
                if (!WarlokCore::GAllowFaceDown) {
                    h = card->Rank == 11 ? "POWER-UP: DROP ON ONE OF YOUR MONSTERS" : "SPELL: DROP ON THE BOARD TO CAST";
                } else {
                    h = place_face_down_ ? "FACE-DOWN: SET IT, FLIP IT LATER  \xC2\xB7  TURN YOUR HAND OVER: CAST NOW" : "FACE-UP: CAST NOW  \xC2\xB7  TURN YOUR HAND OVER: SET IT";
                }
            }
            else if (!WarlokCore::GAllowFaceDown) h = "FACE-UP ATTACK";
            else if (!place_face_down_) h = "FACE-UP ATTACK  \xC2\xB7  TURN YOUR HAND OVER: FACE-DOWN";
            else if (!place_def_) h = "FACE-DOWN ATTACK: MOVES THIS TURN  \xC2\xB7  PINCH: DEFENSE  \xC2\xB7  TURN HAND: FACE-UP";
            else h = "FACE-DOWN DEFENSE: HOLDS ITS SQUARE  \xC2\xB7  PINCH: ATTACK  \xC2\xB7  TURN HAND: FACE-UP";
            if (!rail_hint && show_hints && coach_on() && card && WarlokCore::IsNumber(*card) && !place_face_down_) h = "FACE-UP ATTACK";
            // Over the open drawer the stance doesn't matter (a card staged is fusion stuff): the drawer's labels say what
            // staging does, and this line is silent (CH:2519-2521, round 42). The turn and the played-card lines still speak.
            if (card && card_near_tray_ && duel_.Current == 0 && (WarlokCore::CanPlayCard(duel_) || WarlokCore::IsFreePlay(*card))) h.clear();
            held_hint_shown_ = h;
            if (!h.empty()) {
                const float ch = 0.09f * 1024.0f / 734.0f;
                paint_sign(sign_hint_, h, col);
                draw_sign(sign_hint_, dragging_card_pos_ + glm::vec3(0.0f, ch + 0.03f, 0.0f), 1.0f);
            }
        }
    }

    // The fusion callout over the fan (CH:2569-2599, 2649-2659), with no card held, on your turn before your card is
    // played, off the rails, the drawer empty: the best fusion in your hand against the best field fusion onto one of your
    // monsters, whichever is stronger, and how to make it. Worked out when the table changes, not each frame.
    {
        const auto& me = duel_.Players[0];
        const bool can = helper_text_on() && dragging_card_idx_ < 0 && !dragging_bundle_ && duel_.Current == 0 && !me.bCardPlayed && drawer_card_ids_.empty() &&
                         !rails_on() && !battle_.active && !duel_.IsOver();
        if (can) {
            const uint64_t key = (static_cast<uint64_t>(duel_.Turn) << 40) ^ (static_cast<uint64_t>(duel_action_count_) << 20) ^
                                 (static_cast<uint64_t>(me.Hand.Num()) << 8) ^ static_cast<uint64_t>(duel_.Pieces.Num());
            if (key != fan_callout_key_) {
                fan_callout_key_ = key;
                fan_callout_.clear();
                WarlokCore::FFusionResult hand_fr;
                bool has_hand = false;
                const TArray<int32> offer = WarlokCore::BestFusionPicks(me.Hand, {});
                if (offer.Num() >= 2) {
                    TArray<WarlokCore::FCard> cards;
                    for (const int32 i : offer) if (i >= 0 && i < me.Hand.Num()) cards.Add(me.Hand[i]);
                    has_hand = WarlokCore::FusionResult(cards, hand_fr);
                }
                const WarlokCore::FFieldFusionOffer field = WarlokCore::BestFieldFusion(duel_, 0);
                auto head_of = [](const std::string& what, const WarlokCore::FFusionResult& fr) {
                    const std::string tag = u8(WarlokCore::ShortBurstTag(fr.Hand));
                    return what + " -> " + upper(u8(fr.Name)) + " (" + std::to_string(fr.Atk) + " ATK" + (tag.empty() ? "" : " \xC2\xB7 " + tag) + ")";
                };
                if (field.IsValid() && (!has_hand || field.Result.Atk > hand_fr.Atk)) {
                    const std::string host = upper(u8(field.HostName));
                    const bool one = field.HandIndices.Num() == 1 && field.HandIndices[0] >= 0 && field.HandIndices[0] < me.Hand.Num();
                    fan_callout_ = head_of("FIELD FUSE", field.Result) + "\n" +
                                   (one ? "DROP " + u8(WarlokCore::CardLabel(me.Hand[field.HandIndices[0]])) + " ON " + host : "FUSE IN DRAWER -> " + host);
                    fan_callout_col_ = 0x39FF88;   // Phos
                } else if (has_hand) {
                    fan_callout_ = head_of(u8(WarlokCore::HintLabel(static_cast<int32>(hand_fr.Hand))), hand_fr) + "\nPULL DRAWER & HOVER TO FUSE";
                    fan_callout_col_ = 0xF0D890;   // GoldHi
                }
            }
        }
        // Your fan hand at the felt pad, nothing held: what it can do there comes first (CH:2499-2505): take the cards back, or
        // (the fan in the hand, the hand low over the pad) set them down.
        std::string pad_line;
        if (helper_text_on() && !rails_on()) {
            const DuelHand& fh = dh_[fan_hand()];
            if (dragging_card_idx_ < 0 && !dragging_bundle_ && fh.live && !fh.ray && rest_rho(fh.palm) <= 1.1f) {
                if (rest_set_) pad_line = "PINCH: TAKE YOUR CARDS BACK";
                else if (fan_in_hand_ && rest_armed_ && tm_height(fh.palm) < 0.82f) pad_line = "LOWER YOUR HAND: SET YOUR CARDS DOWN";
            }
        }
        const bool show = !pad_line.empty() || (can && !fan_callout_.empty());
        if (show || fan_callout_a_ <= 0.002f) fan_pad_line_shown_ = pad_line;   // fading out to nothing, it keeps its words
        const std::string& line = !fan_pad_line_shown_.empty() ? fan_pad_line_shown_ : fan_callout_;
        fan_callout_a_ = settings_.reduced_motion ? (show ? 1.0f : 0.0f) : std::clamp(fan_callout_a_ + (show ? dt / 0.15f : -dt / 0.12f), 0.0f, 1.0f);
        if (fan_callout_a_ > 0.002f && !line.empty() && dragging_card_idx_ < 0 && !dragging_bundle_) {
            // over the fan's far edge: the radius, half a card, the hover's lift and 3 cm along the fan's up, 7.5 cm up clear of
            // the turntable's rim, 5 cm toward the eye
            const float ch = 0.09f * 1024.0f / 734.0f;
            glm::vec3 at = fan_.pivot + fan_.u * (0.086f + ch * 0.5f + 0.022f + 0.03f) + glm::vec3(0.0f, 0.075f, 0.0f);
            at += glm::normalize(fan_eye_ - at) * 0.05f;
            paint_sign(sign_hint_, line, !fan_pad_line_shown_.empty() ? kGoldHi : ui::Color::hex(fan_callout_col_));
            draw_sign(sign_hint_, at, fan_callout_a_ * fan_callout_a_ * (3.0f - 2.0f * fan_callout_a_));
        }
    }

    // The piece tag (PC:2237-2244, DC:1635-1690): over the piece your hand is at, when you hold no card and no face-off
    // plate is up; 16 x 14 uu over it plus the figure.
    const bool holding = dragging_card_idx_ >= 0 || dragging_bundle_;
    const WarlokCore::FPiece* p = (!holding && !battle_.active && hovered_bx_ >= 0) ? WarlokCore::PieceAt(duel_, hovered_bx_, hovered_by_) : nullptr;
    if (!holding) held_hint_shown_.clear();
    if (!p) { tag_shown_.clear(); return; }
    const bool mine = p->Owner == 0;
    const bool show_hints = helper_text_on() && !rails_on();
    std::string t;
    if (WarlokCore::IsHiddenFrom(*p, 0)) {
        t = show_hints ? ("FACE-DOWN CARD  \xC2\xB7  " + upper(u8(WarlokCore::HiddenCardKind())) + "\nATTACK IT TO FLIP IT  \xC2\xB7  PINCH IT TO LOOK")
                       : std::string("FACE-DOWN CARD");
    } else if (p->Kind == WarlokCore::EPieceKind::Leader) {
        t = upper(u8(p->Name)) + "\n" + (mine ? "YOUR" : "RIVAL") + " LEADER  \xC2\xB7  CHIPS " + std::to_string(duel_.Players[p->Owner].LP);
    } else if (WarlokCore::IsSetCard(*p)) {
        t = upper(u8(p->Name)) + "\n" + (p->Kind == WarlokCore::EPieceKind::Trap ? "TRAP" : "SPELL") + "  \xC2\xB7  SET FACE-DOWN";
    } else {
        t = upper(u8(p->Name)) + "\nATK " + std::to_string(WarlokCore::EffectiveAtk(duel_, *p)) + "  DEF " +
            std::to_string(WarlokCore::EffectiveDef(duel_, *p)) + "  \xC2\xB7  " +
            (p->bFaceDown ? "FACE-DOWN" : p->Stance == WarlokCore::EStance::Def ? "DEFENSE" : "ATTACK");
        if (!mine && show_hints) t += "\nPINCH IT TO READ ITS CARD";
    }
    // The picked piece's tag says what you can do with it now (SetPieceHint, PC:2290; SelectedPieceHint, PC:2750-2792).
    if (mine && u8(p->Id) == selected_piece_id_) {
        const std::string hint = selected_piece_hint();
        if (!hint.empty()) t += "\n" + hint;
    }
    float fig_top = 0.0f;
    glm::vec3 at = board_square_world(p->X, p->Y, 0.0f);
    if (auto it = piece_vis_.find(u8(p->Id)); it != piece_vis_.end()) {
        at = it->second.pos;
        fig_top = it->second.scale_cm * it->second.fig_scale / 2030.0f;
    }
    tag_shown_ = t;
    paint_sign(sign_tag_, t, mine ? kGoldHi : kRedHi);
    draw_sign(sign_tag_, at + glm::vec3(0.0f, std::max(16.0f * kTable, fig_top + 0.03f), 0.0f), 1.0f);
}

// SelectedPieceHint (PC:2750-2792), hands-native: what holding your picked piece does. Its stance switched by the other hand's
// pinch, a face-down one turned face-up by turning the carrying hand over, a set card's ways to go.
std::string WarlokXrGame::selected_piece_hint() const {
    if (!helper_text_on() || rails_on()) return {};
    const auto* p = selected_piece_id_.empty() ? nullptr : WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(selected_piece_id_));
    if (!p || p->Owner != 0 || duel_.Current != 0 || battle_.active) return {};
    const bool set_moves = WarlokCore::IsSetCard(*p) && WarlokCore::CanAct(duel_, *p);
    if (p->Kind == WarlokCore::EPieceKind::Spell) {
        if (p->bHasCard && p->Card.Rank == 11 && WarlokCore::MonstersOf(duel_, 0).Num() > 0) {
            return set_moves ? "SET IT DOWN ON YOUR MONSTER OR A GREEN SQUARE\nOR TURN YOUR HAND OVER: CAST IT"
                             : "SET IT DOWN ON YOUR MONSTER, OR TURN YOUR HAND OVER: CAST IT";
        }
        return set_moves ? "SET IT DOWN ON A GREEN SQUARE TO MOVE IT\nOR TURN YOUR HAND OVER: CAST IT" : "PICK IT UP AND TURN YOUR HAND OVER: CAST IT";
    }
    if (p->Kind == WarlokCore::EPieceKind::Trap) {
        return set_moves ? "SET IT DOWN ON A GREEN SQUARE TO MOVE IT\nIT SPRINGS WHEN A RIVAL COMES" : "IT HAS MOVED THIS TURN: IT SPRINGS WHEN A RIVAL COMES";
    }
    if (p->Kind == WarlokCore::EPieceKind::Leader) {
        bool onto_own = false;
        for (const auto& m : WarlokCore::LegalMoves(duel_, *p)) {
            const auto* occ = WarlokCore::PieceAt(duel_, m.X, m.Y);
            onto_own = onto_own || (occ && occ->Owner == 0 && occ->Id != p->Id);
        }
        return WarlokCore::CanAct(duel_, *p) && onto_own ? "GREEN: MOVE YOUR LEADER\nAMBER: ONTO YOUR OWN UNIT, WHICH IS DESTROYED" : "";
    }
    if (p->Kind != WarlokCore::EPieceKind::Monster) return {};
    const bool def = p->Stance == WarlokCore::EStance::Def;
    const bool can_move = WarlokCore::CanAct(duel_, *p) && !def;
    const std::string doit = WarlokCore::GAllowFaceDown ? "HOLD IT, PINCH WITH YOUR OTHER HAND"
                                                        : "PINCH IT AGAIN, OR HOLD AND PINCH WITH YOUR OTHER HAND";
    std::string a;
    if (p->bFaceDown) a = "HOLD IT AND TURN YOUR HAND OVER: FLIP FACE-UP (FREE)";
    else if (p->bActed && !p->bDefSwitched) a = "IT MOVED: NO SWITCH THIS TURN";
    else if (def) a = doit + ": ATTACK" + (p->bDefSwitched ? "" : " (USES ITS MOVE)");
    else a = doit + ": DEFENSE (THEN NO MOVE)";
    if (def) return a + "\nIN DEFENSE IT HOLDS ITS SQUARE";
    return a + (can_move ? "\nOR SET IT DOWN ON A GREEN SQUARE" : "\nNO MOVE LEFT THIS TURN");
}

// The move marker while you carry a piece (PC:2682-2697, 2815-2980): on the legal square under it a glow column (0.07 tile
// wide, 1.6 tiles tall) and a disc (0.62 tile), attack (1, 0.22, 0.12) or move (1, 0.74, 0.3); on top a label of
// WarlokCore::PreviewMove's lines, Win in Vfd, a direct or lethal hit GoldHi, a loss RedHi, a trade or stalemate Amber.
void WarlokXrGame::render_move_marker() {
    if (dragging_piece_id_.empty() || hovered_bx_ < 0) return;
    const auto* p = WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(dragging_piece_id_));
    if (!p) return;
    bool legal = false, attack = false;
    for (const auto& m : legal_moves_for(*p)) {   // on rails the step's square alone
        if (m.X == hovered_bx_ && m.Y == hovered_by_) { legal = true; attack = m.bAttack; }
    }
    if (!legal) return;
    std::string who = upper(u8(FString(WarlokRun::CurrentNode(run_).RivalName)));
    if (const size_t sp = who.find(' '); sp != std::string::npos) who = who.substr(0, sp);
    const auto pv = WarlokCore::PreviewMove(duel_, p->Id, hovered_bx_, hovered_by_, ui::utf8_to_fstr(who.empty() ? "RIVAL" : who));
    using O = WarlokCore::EMoveOutcome;
    ui::Color col = attack ? ui::Color::hex(0xE0454B) : kGoldHi;
    switch (pv.Outcome) {
        case O::Win: col = ui::Color::hex(0x4DFFC9); break;
        case O::Direct: case O::Lethal: col = kGoldHi; break;
        case O::Lose: case O::CrushDanger: col = kRedHi; break;
        case O::Trade: case O::Stalemate: case O::Hidden: case O::OwnStep: col = ui::Color::hex(0xFFB000); break;
        default: break;
    }
    const glm::vec3 glow = attack ? glm::vec3(1.0f, 0.22f, 0.12f) : glm::vec3(1.0f, 0.74f, 0.3f);
    const glm::mat4 place = set_place();
    const glm::mat4 bue = board_ue();
    const glm::vec3 c((hovered_bx_ - 3) * 116.0f, (hovered_by_ - 3) * 116.0f, 12.5f);
    auto column = [&](const glm::vec3& at, const glm::vec3& size, float alpha) {
        render::DrawItem d;
        d.mesh = mesh_mgr_->unit_cylinder();
        d.model = ue::model(place, bue * ue::trs(at, glm::mat4(1.0f), size / 100.0f));
        d.mode = render::kMatUnlit;
        d.base_color = glm::vec4(glow, alpha);
        d.rim_color = glow;
        d.rim_strength = 1.6f;
        d.transparent = true;
        renderer_->submit_mesh(d);
    };
    const float h = 1.6f * 116.0f;
    column(c + glm::vec3(0.0f, 0.0f, h * 0.5f), glm::vec3(0.07f * 116.0f, 0.07f * 116.0f, h), 0.75f);
    column(c + glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.62f * 116.0f, 0.62f * 116.0f, 1.5f), 0.55f);
    std::string t = upper(u8(pv.Top));
    if (!pv.Bottom.IsEmpty()) t += "\n" + upper(u8(pv.Bottom));
    if (t.empty()) return;
    paint_sign(sign_marker_, t, col);
    draw_sign(sign_marker_, glm::vec3(place * ue::to_engine() * bue * glm::vec4(c + glm::vec3(0.0f, 0.0f, h + 20.0f), 1.0f)), 1.0f);
}

// The gold teacher hand in a duel (WarlokXRTeacher.cpp:275-629): it plays the coach's or the lesson's demonstration (CoachDemo
// / RailDemo) in a 3.9 s loop (TE:36): it appears 6 cm over the thing by 0.45 s, has reached down and pinched by 0.85, carries
// a gold copy of the card (a disc for a monster) on an arc 8 cm high to the target by 2.05, lets go by 2.35, has lifted away
// by 2.85, then a pause. Seven dots mark the way. The thing to touch glows, a slow pulse (TE:603-627): a gold halo behind the
// card in the fan; a ring round the monster's square, the drawer's pull or the hourglass. On the face-up lesson the hand
// and its card turn over mid-carry (TE:545-551, 565-568); on the coach's second turn the card turns sideways for defence
// (TE:569-571); the end-turn step twists the hourglass 180 degrees. It steps aside for 6 s when a hand of yours comes within
// 14 cm of its start or you hold something, fading out over 120 ms and back in over 220 (TE:498-511, 46-51).
bool WarlokXrGame::teacher_duel(float dt, glm::vec3& pinch_at, glm::vec3& toward, float& pinch, float& alpha, float& roll) {
    teacher_t_ += dt;   // the clock: the loop and the pulses run on it
    auto fade_hand = [&](float goal) {
        if (settings_.reduced_motion) { teacher_hand_a_ = goal; return; }
        teacher_hand_a_ += (goal - teacher_hand_a_) * (1.0f - std::exp(-4.6f * dt / (goal > teacher_hand_a_ ? 0.22f : 0.12f)));
        if (std::fabs(teacher_hand_a_ - goal) < 0.01f) teacher_hand_a_ = goal;
    };
    auto none = [&]() {   // nothing to show: the next step's loop starts at its beginning (TE:527)
        fade_hand(0.0f);
        teacher_t_ = 0.0f;
        return false;
    };
    if (duel_.Current != 0 || battle_.active || pause_open_ || duel_.IsOver()) return none();
    WarlokCore::FCoachDemo demo;
    // A drawer lesson's four moves (TE:300-350): the pull open, each card to its bed, the pull shut, the risen stack to its square.
    bool lesson = false, open_drawer = false, to_drawer = false, shut_drawer = false, from_drawer = false, flip_demo = false;
    int beds_filled = 0;
    if (rails_on()) {
        const auto rstep = rail_step();
        if (!rstep.IsLesson()) return none();
        lesson = true;
        flip_demo = rstep.Lesson == WarlokCore::ERailLesson::Summon && WarlokCore::PlayStartsFaceDown(duel_, true, false, false, false);   // Run v2 plays face-up already: no hand-flip demo
        // The drawer's cards are the ones already picked (TE:316-327), so the hand shows the next card to lay in.
        const TArray<int32> in_tray = rail_picked(rstep, false);
        beds_filled = in_tray.Num();
        demo = WarlokCore::RailDemo(duel_, rstep, in_tray);
        if (rstep.Lesson == WarlokCore::ERailLesson::Fusion || rstep.Lesson == WarlokCore::ERailLesson::Burn) {
            bool ready = false;
            if (rstep.Lesson == WarlokCore::ERailLesson::Burn) {
                ready = rstep.Cards.Num() > 0 && in_tray.Contains(rstep.Cards[0]) && in_tray.Num() >= 2;
            } else {
                int missing = 0;
                for (const int32 i : rstep.Cards) missing += in_tray.Contains(i) ? 0 : 1;
                ready = missing == 0 && in_tray.Num() > 0;
            }
            const bool drawn = drawer_slide_ >= 0.9f;
            open_drawer = !ready && !drawn;
            to_drawer = !ready && drawn;
            shut_drawer = ready && drawn;
            from_drawer = ready && !drawn;
            if (from_drawer && in_tray.Num() > 0) demo.HandIndex = in_tray[0];   // the risen stack leaves from its first card
        }
    } else if (coach_on()) {
        demo = WarlokCore::CoachDemo(duel_, 0, WarlokCore::CoachStep(WarlokCore::TurnLeft(duel_, 0)));
    }
    if (!demo.IsValid()) return none();
    {
        // each new demonstration, in the log (TE:352-360)
        const int key = ((((static_cast<int>(demo.Step) * 16 + demo.HandIndex + 1) * 8 + demo.From.X + 1) * 8 + demo.From.Y + 1) * 8 + demo.To.X + 1) * 8 + demo.To.Y + 1;
        if (key != teacher_shown_key_) {
            teacher_shown_key_ = key;
            WARLOK_LOG_INFO("WARLOK_XRTEACH step %d card %d from %d,%d to %d,%d lit %d%s", static_cast<int>(demo.Step), demo.HandIndex, demo.From.X,
                            demo.From.Y, demo.To.X, demo.To.Y, demo.Lit.Num(), flip_demo ? " (the hand turns over)" : "");
        }
    }

    // Where the move starts and ends, and the thing to touch (TE:450-494).
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    glm::vec3 from, to, glow_at;
    WorldQuad card_q;   // the fan card the demonstration carries
    bool card = false, hourglass = false, pull = false;
    if (demo.Step == WarlokCore::ECoachStep::EndTurn) {
        glow_at = hourglass_world() - up * 0.06f;
        from = to = hourglass_world() + up * 0.04f;
        hourglass = true;
    } else if (demo.Step == WarlokCore::ECoachStep::PlayCard && (open_drawer || shut_drawer)) {
        // The brass pull, 24 cm along the drawer's own slide (TE:460-467).
        const float a = glm::radians(-125.0f);
        from = glow_at = drawer_pull_world();
        to = from + tm_dir({ std::cos(a) * side_sign(), std::sin(a), 0.0f }) * (open_drawer ? 0.24f : -0.24f);
        pull = true;
    } else if (demo.Step == WarlokCore::ECoachStep::PlayCard && demo.HandIndex >= 0 && demo.HandIndex < duel_.Players[0].Hand.Num() && demo.To.X >= 0) {
        card_q = from_drawer ? fusion_stack_quad(0, std::max(1, beds_filled)) : hand_card_quad(demo.HandIndex, duel_.Players[0].Hand.Num(), 0.0f, false);
        from = glow_at = card_q.center;
        // each card into the next free bed first (TE:478-480, CH:1088-1093), then the stack to the square; 1 cm over either
        to = (to_drawer ? bed_card_quad(std::min(beds_filled, 4)).center : board_square_world(demo.To.X, demo.To.Y, 0.0f)) + up * 0.01f;
        card = true;
    } else if (demo.Step == WarlokCore::ECoachStep::MoveUnits && demo.From.X >= 0 && demo.To.X >= 0) {
        glow_at = board_square_world(demo.From.X, demo.From.Y, 0.0f);
        from = glow_at + up * 0.09f;
        to = board_square_world(demo.To.X, demo.To.Y, 0.09f);
    } else {
        return none();
    }
    auto ring_at = [&](const glm::vec3& base, float cm, float intensity) {
        if (props_.ring == render::kInvalidMesh || carry_ring_mat_[0] < 0) return;
        const float r = cm / 7.8f * 14.0f;
        render::DrawItem ring;
        ring.mesh = props_.ring;
        ring.model = glm::translate(glm::mat4(1.0f), base) * glm::scale(glm::mat4(1.0f), glm::vec3(r / 2030.0f * 100.0f));
        ring.use_mesh_materials = true;
        ring.material_overrides = single_mat(carry_ring_mat_[0]);
        ring.base_color = glm::vec4(1.0f, 1.0f, 1.0f, intensity);
        renderer_->submit_mesh(ring);
    };
    // Stepping aside while you reach for it or hold something; back after 6 s of nothing (TE:496-511). Either hand.
    const bool holding = dragging_card_idx_ >= 0 || dragging_bundle_ || !dragging_piece_id_.empty();
    bool reaching = holding;
    for (const DuelHand& h : dh_) reaching = reaching || (h.live && h.lost_t <= 0.0f && glm::length(h.palm - from) < 0.14f);
    if (teacher_capture_frames_ > 0) { --teacher_capture_frames_; reaching = false; }   // a still of the demonstration (teacher_for_capture)
    if (reaching) teacher_aside_ = 6.0f;
    else teacher_aside_ = std::max(0.0f, teacher_aside_ - dt);
    fade_hand(teacher_aside_ <= 0.0f ? 1.0f : 0.0f);
    const float hand_a = teacher_hand_a_;
    if (hand_a <= 0.01f) {
        // While you hold the lesson's card or piece, a gold ring stays on where it goes (TE:514-526): 5.1 cm, pulsing 1.2 s.
        if (lesson && holding && !hourglass) {
            const float pulse = settings_.reduced_motion ? 1.0f : 0.65f + 0.35f * std::sin(teacher_t_ * 6.28318f / 1.2f);
            const glm::vec3 drop = (demo.To.X >= 0 && !to_drawer) ? board_square_world(demo.To.X, demo.To.Y, 0.0f) : to;
            ring_at(drop + up * 0.004f, 5.1f, 1.3f + 0.8f * pulse);
        }
        return false;
    }

    // The loop (TE:530-551). Reduced motion: no travel; the hand rests at the thing, pinched, and the copy waits on the square.
    constexpr float kAppear = 0.45f, kPinch = 0.85f, kCarry = 2.05f, kRelease = 2.35f, kLeave = 2.85f, kLoop = 3.9f;
    auto ramp = [](float t, float a, float b) { return std::clamp((t - a) / std::max(b - a, 1e-4f), 0.0f, 1.0f); };
    auto ease_out = [](float u) { u = std::clamp(u, 0.0f, 1.0f); return 1.0f - std::pow(1.0f - u, 3.0f); };   // fast start, soft landing
    auto arc = [&](float u, float lift) { return glm::mix(from, to, u) + up * (lift * 4.0f * u * (1.0f - u)); };
    auto smooth = [](float a, float b, float x) { const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); };
    const bool still = settings_.reduced_motion;
    const float t = still ? kPinch : std::fmod(teacher_t_, kLoop);
    const bool twist = hourglass;
    toward = glm::length(to - from) < 1e-4f ? from - fan_eye_ : to - from;
    const float lift = twist ? 0.0f : 0.08f;
    float a = ramp(t, 0.0f, kAppear) * (1.0f - ramp(t, kRelease, kLeave));
    if (t >= kLeave) a = 0.0f;
    pinch = ramp(t, kAppear + 0.2f, kPinch) * (1.0f - ramp(t, kCarry, kRelease));
    const float u = ease_out(ramp(t, kPinch, kCarry));
    if (t < kPinch) pinch_at = from + up * ((1.0f - ease_out(ramp(t, 0.0f, kPinch))) * 0.06f);        // reaching down
    else if (t < kRelease) pinch_at = twist ? from : arc(u, lift);                                    // carrying (or turning)
    else pinch_at = to + up * (ease_out(ramp(t, kRelease, kLeave)) * 0.05f);                          // lifting away
    if (still) { pinch_at = from; pinch = 1.0f; a = 1.0f; }
    const float flip_deg = flip_demo ? (still ? 180.0f : 180.0f * smooth(0.22f, 0.68f, u)) : 0.0f;
    roll = twist ? (still ? 0.0f : 180.0f * u) : flip_deg;
    alpha = 0.75f * a * hand_a;

    // The gold parts are Unreal's M_WarlokGlow in the teacher's gold, each with its own Glow (TE:114-119).
    auto gold_part = [&](render::MeshId mesh, const glm::mat4& model, float glow) {
        if (teacher_gold_mat_ < 0 || glow <= 0.004f) return;
        render::DrawItem d;
        d.mesh = mesh;
        d.model = model;
        d.use_mesh_materials = true;
        d.material_overrides = single_mat(teacher_gold_mat_);
        d.glow_scale = glow;
        renderer_->submit_mesh(d);
    };
    auto basis = [](const glm::vec3& x, const glm::vec3& y, const glm::vec3& z, const glm::vec3& at) {
        glm::mat4 m(1.0f);
        m[0] = glm::vec4(x, 0.0f);
        m[1] = glm::vec4(y, 0.0f);
        m[2] = glm::vec4(z, 0.0f);
        m[3] = glm::vec4(at, 1.0f);
        return m;
    };
    // The gold copy rides the pinch (the real card or piece never moves); still, it waits on the square (TE:553-587).
    const bool carrying = !twist && (still || (t >= kPinch - 0.05f && t < kRelease));
    const glm::vec3 copy_at = (still ? to : (t < kCarry ? arc(u, lift) : to)) - up * 0.015f;
    const float copy_glow = 1.1f * (still ? 0.7f : 0.85f) * hand_a;
    glm::vec3 fwd(toward.x, 0.0f, toward.z);
    fwd = glm::length(fwd) > 1e-4f ? glm::normalize(fwd) : glm::vec3(0.0f, 0.0f, -1.0f);
    if (carrying && card && !pull) {
        // A card's size (6.3 x 8.8 cm, 0.4 thick). It tips from the fan's angle to flat on the way, its long side along the
        // carry; on the face-up lesson it rolls 180 degrees about the carry mid-way, turned over as the hand turns; on the
        // coach's second turn it turns sideways, as a card set in defence lies.
        const glm::quat fan_q = glm::quat_cast(glm::mat3(card_q.right, card_q.normal, glm::cross(card_q.right, card_q.normal)));
        const glm::quat flat_q = glm::quat_cast(glm::mat3(glm::cross(up, fwd), up, fwd));
        glm::quat q = glm::slerp(fan_q, flat_q, still ? 1.0f : u);
        const bool def = WarlokCore::GAllowFaceDown && !flip_demo && settings_.coach_turns == WarlokCore::CoachDefenseTurn;
        const float side = def ? (still ? 1.0f : smooth(0.35f, 0.65f, u)) : 0.0f;
        q = glm::angleAxis(glm::radians(90.0f * side), up) * glm::angleAxis(glm::radians(flip_deg), fwd) * q;
        gold_part(mesh_mgr_->unit_box(), glm::translate(glm::mat4(1.0f), copy_at) * glm::mat4_cast(q) *
                                         glm::scale(glm::mat4(1.0f), glm::vec3(0.063f, 0.004f, 0.088f)), copy_glow);
    }
    if (carrying && demo.Step == WarlokCore::ECoachStep::MoveUnits) {   // a 6 cm disc, 6 cm under the copy's place
        gold_part(mesh_mgr_->unit_cylinder(), glm::translate(glm::mat4(1.0f), copy_at - up * 0.06f) *
                                              glm::scale(glm::mat4(1.0f), glm::vec3(0.06f, 0.006f, 0.06f)), copy_glow);
    }
    // The dotted path, in front of the move (TE:589-601): seven 1.1 cm dots.
    for (int k = 1; k <= 7 && !twist; ++k) {
        gold_part(mesh_mgr_->unit_sphere(), glm::translate(glm::mat4(1.0f), arc(k / 8.0f, lift) - up * 0.015f) *
                                            glm::scale(glm::mat4(1.0f), glm::vec3(0.011f)), 1.4f * hand_a);
    }
    // The thing to touch glows, a slow pulse (TE:602-627).
    const float pulse = still ? 1.0f : 0.65f + 0.35f * std::sin(teacher_t_ * 6.28318f / 1.4f);
    if (card && !pull) {
        // The gold halo behind the card in the fan (TE:608-612): Unreal's cylinder scaled (0.075, 0.1, 0.002) and pitched 90
        // degrees in the card's frame is a disc 10 cm across the card and 7.5 cm along it, 0.2 cm thick, 0.4 cm behind it.
        // The card is 9 cm by 12.6, so it shows as half a centimetre of gold past the middle of each long side, where the
        // fan's other cards don't cover it.
        gold_part(mesh_mgr_->unit_cylinder(), basis(card_q.right * 0.10f, card_q.normal * 0.002f, -card_q.up * 0.075f, glow_at - card_q.normal * 0.004f),
                  1.6f * pulse * hand_a);   // (-up: a right-handed frame, so its faces aren't culled)
    } else {
        // A ring of gold light round the monster's square, the drawer's pull or the hourglass, clear in the middle (TE:613-622).
        ring_at(glow_at + up * 0.003f, hourglass ? 8.0f : pull ? 3.8f : 4.9f, (1.2f + 0.8f * pulse) * hand_a);
    }
    return alpha > 0.0075f;
}

// The gold hand's demonstration, for stills (--capture-all waits 40 frames at 60 a second before each): the first match
// from its stacked deal, `step` of the rails' own actions played (0: PLAY A MONSTER FACE-UP, 1: MOVE YOUR CAPTAIN, 2: END
// YOUR TURN), and the loop `at` seconds in when the still is taken.
void WarlokXrGame::teacher_for_capture(int step, float at) {
    jump_to_screen_for_capture(XrScreen::Duel);
    settings_.tips_enabled = true;
    settings_.tutorial_done = false;
    settings_.coach_turns = 0;
    run_ = WarlokRun::StartRun(42, WarlokRun::GMixedDecks > 0 ? WarlokRun::EStarterDeck::Mixed : WarlokRun::EStarterDeck::Samurai);
    while (run_.Phase == WarlokRun::EPhase::Draft && !run_.PickOffer.IsEmpty()) {
        WarlokRun::PickCard(run_, WarlokRun::AutoPickIndex(run_));
    }
    begin_current_node_duel();
    for (int k = 0; k < step && rails_on(); ++k) {
        // the step's own action, straight into the rules' state: a still of the next step, not of this one's effects
        const auto r = WarlokCore::ApplyAction(duel_, bot_next_duel_action());
        if (!r.Ok()) break;
        duel_ = r.State;
        ++duel_action_count_;
    }
    sync_duel_visuals(0.05f);
    duel_hud_dirty_ = true;
    selected_hand_idx_ = -1;   // (an earlier still's picked card)
    selected_piece_id_.clear();
    teacher_t_ = std::max(0.0f, at - 40.0f / 60.0f);
    teacher_aside_ = 0.0f;
    teacher_hand_a_ = 1.0f;
    teacher_capture_frames_ = 45;   // the desk preview's own hands hold the fan: they don't send the gold hand aside in a still
}

} // namespace warlok::game
