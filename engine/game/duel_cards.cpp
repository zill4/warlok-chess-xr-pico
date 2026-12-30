// The cards in XR as Unreal's AWarlokXRCardHand makes them (2026-12-04, Source/WarlokChessXR/WarlokXRCardHand.cpp): a real
// 9 x 12.56 cm card of a face and a back round a card-stock core, the hand fanned in the left hand while it is up (else
// on the felt pad), the card rest and the decks on the felt.

#include "game/warlok_xr_game.h"
#include "game/ue_space.h"
#include "core/motion.h"
#include "core/log.h"

#include <cstdlib>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

namespace warlok::game {

namespace {

constexpr float kSetFloorZ = -1051.5f;                    // table metres' origin (WarlokXRTable.h:184)
constexpr float kTmUu = 1400.0f;                          // uu a table metre (SetScale 14 x 100)
constexpr float kCardW = 0.09f;                           // CardWcm 9 (real)
constexpr float kCardH = 0.09f * 1024.0f / 734.0f;        // x CardAspect 1.3951 = 12.556 cm

glm::vec3 ortho(const glm::vec3& v, const glm::vec3& n, const glm::vec3& fallback) {
    const glm::vec3 o = v - n * glm::dot(v, n);
    const float l = glm::length(o);
    return l > 1e-5f ? o / l : fallback;
}

} // namespace

// Table metres (WarlokXRTable.h:55-56): Real(x, y, z) = SetFloor + (x, y, z) x 1400 uu, +X the player's left, +Y away.
glm::vec3 WarlokXrGame::tm_world(const glm::vec3& tm) const {
    return glm::vec3(set_place() * ue::to_engine() * glm::vec4(tm.x * kTmUu, tm.y * kTmUu, kSetFloorZ + tm.z * kTmUu, 1.0f));
}

glm::vec3 WarlokXrGame::tm_dir(const glm::vec3& tm) const {
    return glm::normalize(glm::vec3(set_place() * ue::to_engine() * glm::vec4(tm, 0.0f)));
}

// FanFrame (WarlokXRCardHand.cpp:1154-1178) and when the fan is in the hand (:713-721, 3270-3282): the left hand
// (warlok.XR.HandSide 0) tracked and above table metres z 0.74, kept until it drops under 0.69; else the felt pad.
void WarlokXrGame::update_fan(const xr::XrFrameInput& input, float dt) {
    const auto& lh = input.hands[fan_hand()];   // the fan rides the off hand: the left, or the right with LEFT-HANDED on (CH:713-716)
    const glm::vec3 eye = input.head.pos;
    fan_eye_ = eye;
    if (lh.tracked) {
        // One-Euro filter on the grip (min cutoff 1.2 Hz, beta 0.25 on cm/s; :73-78).
        if (!fan_grip_init_) { fan_grip_ = lh.palm_pos; fan_grip_init_ = true; }
        const glm::vec3 d = lh.palm_pos - fan_grip_;
        const float speed_cm = glm::length(d) / std::max(dt, 1e-4f) * 100.0f;
        const float cutoff = 1.2f + 0.25f * speed_cm;
        const float tau = 1.0f / (6.2831853f * cutoff);
        fan_grip_ += d * (1.0f / (1.0f + tau / std::max(dt, 1e-4f)));
    }
    const float up_y = tm_world({ 0.0f, 0.0f, 0.74f }).y, down_y = tm_world({ 0.0f, 0.0f, 0.69f }).y;
    // Set down on the felt pad (UpdateRest, CH:1204-1216): the fan hand over the pad (inside its rim) and under 0.725 table
    // metres for 0.3 s puts your cards down there, and they stay while the hand goes elsewhere, over the board too, until that
    // hand takes them back (take_cards_back). Once taken back, the hand must leave the pad (out past 1.2 of its rim, or up
    // over 0.78) before it can set them down again.
    {
        const float rho = lh.tracked ? rest_rho(lh.palm_pos) : 99.0f;
        const float zr = lh.tracked ? tm_height(lh.palm_pos) : 0.0f;
        if (rho > 1.2f || zr > 0.78f) rest_armed_ = true;
        const bool down = lh.tracked && !rest_set_ && rest_armed_ && rho <= 1.0f && zr < 0.725f && screen_ == XrScreen::Duel;
        rest_dwell_ = down ? rest_dwell_ + dt : 0.0f;
        if (rest_dwell_ >= 0.3f) {
            rest_set_ = true;
            rest_dwell_ = 0.0f;
            if (xr_session_) xr_session_->trigger_haptic(fan_hand(), 0.4f, 40.0f);
            if (audio_) audio_->play_sfx("S_CardPlace", 0.6f, 1.0f);
            WARLOK_LOG_INFO("WARLOK_XRHAND your cards set down on the pad");
        }
    }
    const bool want = !rest_set_ && lh.tracked && (fan_in_hand_ ? fan_grip_.y > down_y : fan_grip_.y > up_y);
    if (want != fan_in_hand_) {
        fan_from_ = fan_;
        fan_blend_ = settings_.reduced_motion ? 1.0f : 0.0f;
        fan_in_hand_ = want;
    }

    FanFrame target;
    if (fan_in_hand_) {
        // Open: the palm turned to the eye, smoothstep(0.45, 0.85, facing), eased at 6/s (:3209-3213).
        const glm::vec3 palm_n = lh.palm_rot * glm::vec3(0.0f, -1.0f, 0.0f);
        const float facing = glm::dot(palm_n, glm::normalize(eye - fan_grip_));
        const float open_t = ue::smoothstep(0.45f, 0.85f, facing);
        fan_open_ += (open_t - fan_open_) * std::min(1.0f, 6.0f * dt);
        glm::vec3 to_eye = eye - fan_grip_;
        to_eye.y = 0.0f;
        to_eye = glm::length(to_eye) > 1e-4f ? glm::normalize(to_eye) : glm::vec3(0.0f, 0.0f, 1.0f);
        const float o = fan_open_;
        target.pivot = fan_grip_ + glm::vec3(0.0f, 1.0f, 0.0f) * (0.045f + 0.015f * o) + to_eye * (0.015f + 0.015f * o);
        target.n = glm::normalize(eye - target.pivot);
        target.u = ortho(glm::vec3(0.0f, 1.0f, 0.0f), target.n, glm::vec3(0.0f, 0.0f, -1.0f));
        target.open = o;
        target.spread_deg = 15.0f;
    } else {
        // The pad (:144-158, 1171-1177): pivot 10.5 cm short of the card rest toward the seat, tilted 10 deg to it.
        const glm::vec2 m(0.385f * side_sign(), -0.543f);   // on the fan hand's side: mirrored, as the drawer and the props are, for LEFT-HANDED
        const glm::vec2 away = glm::normalize(m - glm::vec2(0.0f, -0.84f));
        const float c10 = std::cos(glm::radians(10.0f)), s10 = std::sin(glm::radians(10.0f));
        const glm::vec2 p = m - away * 0.105f;
        target.pivot = tm_world({ p.x, p.y, 0.63f + 0.012f });
        target.u = tm_dir({ away.x * c10, away.y * c10, s10 });
        target.n = tm_dir({ -away.x * s10, -away.y * s10, c10 });
        target.open = 0.0f;
        target.spread_deg = 10.0f;
        fan_open_ = 0.0f;
    }
    target.r = glm::normalize(glm::cross(target.u, target.n));

    // A switch eases the layout over 0.28 s (cubic out); otherwise the fan rides its frame rigidly.
    if (fan_blend_ < 1.0f) fan_blend_ = std::min(1.0f, fan_blend_ + dt / 0.28f);
    const float e = 1.0f - std::pow(1.0f - fan_blend_, 3.0f);
    fan_.pivot = glm::mix(fan_from_.pivot, target.pivot, e);
    fan_.u = glm::normalize(glm::mix(fan_from_.u, target.u, e));
    fan_.n = glm::normalize(glm::mix(fan_from_.n, target.n, e));
    fan_.u = ortho(fan_.u, fan_.n, target.u);
    fan_.r = glm::normalize(glm::cross(fan_.u, fan_.n));
    fan_.open = glm::mix(fan_from_.open, target.open, e);
    fan_.spread_deg = glm::mix(fan_from_.spread_deg, target.spread_deg, e);
    if (fan_blend_ >= 1.0f) fan_from_ = fan_;
    if (std::getenv("WARLOK_DEBUG_FAN")) {
        WARLOK_LOG_INFO("fan: in_hand %d palm (%.3f %.3f %.3f) grip (%.3f %.3f %.3f) pivot (%.3f %.3f %.3f) eye (%.3f %.3f %.3f) hover %d dwell %.2f a %.2f",
                        fan_in_hand_ ? 1 : 0, lh.palm_pos.x, lh.palm_pos.y, lh.palm_pos.z, fan_grip_.x, fan_grip_.y, fan_grip_.z,
                        fan_.pivot.x, fan_.pivot.y, fan_.pivot.z, eye.x, eye.y, eye.z, hovered_hand_idx_, detail_hover_dwell_, detail_a_);
    }
}

// TakeCardsBack's and UpdateRest's measure (RestRho, CH:1180-1188): where a point is over the pad, as an ellipse of its half
// length (17 cm along it, away from your seat) and half width (11.2 cm); 1 is its rim.
float WarlokXrGame::rest_rho(const glm::vec3& world) const {
    const glm::vec2 m(0.385f * side_sign(), -0.543f);
    const glm::vec2 away = glm::normalize(m - glm::vec2(0.0f, -0.84f));
    const glm::vec3 l = engine_to_tm(world);
    const glm::vec2 d(l.x - m.x, l.y - m.y);
    const float along = glm::dot(d, away) / 0.17f;
    const float across = (d.x * away.y - d.y * away.x) / 0.112f;
    return std::sqrt(along * along + across * across);
}

float WarlokXrGame::tm_height(const glm::vec3& world) const { return engine_to_tm(world).z; }

// TakeCardsBack (CH:1218-1234): the fan hand's pinch (where the fingers meet) or fist (the palm) at the pad, inside 1.25 of
// its rim and under 22 table cm over the felt, takes your cards back into the hand.
bool WarlokXrGame::take_cards_back(int h, bool fist) {
    if (!rest_set_ || h != fan_hand()) return false;
    const DuelHand& d = dh_[h];
    const glm::vec3 at = fist ? d.palm : d.pinch;
    if (rest_rho(at) > 1.25f || tm_height(at) - 0.63f > 0.22f) return false;
    rest_set_ = false;
    rest_armed_ = false;
    fan_in_hand_ = true;
    fan_from_ = fan_;
    fan_blend_ = settings_.reduced_motion ? 1.0f : 0.0f;   // the fan comes up off the pad in the layout's 0.28 s ease
    if (xr_session_) xr_session_->trigger_haptic(h, 0.4f, 40.0f);
    if (audio_) audio_->play_sfx("S_CardPlace", 0.5f, 1.2f);
    WARLOK_LOG_INFO("WARLOK_XRHAND your cards taken back off the pad");
    return true;
}

// Layout (WarlokXRCardHand.cpp:1306-1426): card i of n at phi = (i - (n - 1) / 2) x FanScale x spread x (1 + 0.9 Open)
// round the pivot, its centre 8.6 cm out along Dir (x (1 + 0.3 Open)), later cards nearer the eye; a hovered card
// leans out 2.2 cm and toward the eye 1.2 cm and grows 12 %. Only the cards in the fan count: held and staged ones have left
// it, and each card's place eases to its slot (sync_duel_visuals, B8), so the fan closes over a gap and opens for a card back.
WorldQuad WarlokXrGame::fan_rest_quad(int idx, int total) const { return fan_card_quad(idx, total, 0.0f); }

WorldQuad WarlokXrGame::hand_card_quad(int idx, int total, float /*lift*/, bool selected) const {
    const bool vis = idx >= 0 && idx < static_cast<int>(hand_vis_.size());
    return fan_card_quad(idx, total, selected ? 1.0f : (vis ? hand_vis_[static_cast<size_t>(idx)].hover : 0.0f));
}

WorldQuad WarlokXrGame::fan_card_quad(int idx, int total, float h) const {
    const int n = std::max(1, total);
    const bool vis = idx >= 0 && idx < static_cast<int>(hand_vis_.size());
    const float fan_scale = n > 5 ? glm::mix(1.0f, 5.4f / n, 0.85f) : 1.0f;
    float u = (idx - (n - 1) * 0.5f) * fan_scale, k = static_cast<float>(idx);
    if (vis && hand_vis_[static_cast<size_t>(idx)].fan_set) {
        u = hand_vis_[static_cast<size_t>(idx)].fan_u;
        k = hand_vis_[static_cast<size_t>(idx)].fan_k;
    }
    const float o = fan_.open;
    const float phi = glm::radians(u * fan_.spread_deg * (1.0f + 0.9f * o));
    const glm::vec3 dir = fan_.u * std::cos(phi) + fan_.r * std::sin(phi);
    glm::vec3 c = fan_.pivot + dir * (0.086f * (1.0f + 0.3f * o)) + fan_.n * (k * 0.0014f * (1.0f + o));
    c += dir * (0.022f * h) + fan_.n * (0.012f * h);
    const float sc = 1.0f + 0.12f * h;
    WorldQuad q;
    q.center = c;
    q.up = dir;
    q.normal = fan_.n;
    q.right = glm::normalize(glm::cross(dir, fan_.n));
    q.width = kCardW * sc;
    q.height = kCardH * sc;
    return q;
}

// MakeVis (:84-101, 902-957): the face 0.4 mm toward the viewer, the back 0.4 mm behind turned round, and a 0.6 mm
// core of card stock (97 % of the card) between them.
void WarlokXrGame::draw_card_3d(const WorldQuad& q, render::TextureId face, bool face_down, float alpha, float rim) {
    const render::TextureId back = card_back_w1_ != render::kInvalidTexture ? card_back_w1_ : card_faces_.card_back();
    WorldQuad f = q;
    f.center += q.normal * 0.0004f;
    render::FxQuadDraw fd;
    fd.model = f.model_matrix();
    fd.main_tex = face_down ? back : face;
    fd.mode = render::kFxUiQuad;
    fd.color = glm::vec4(1.0f, 1.0f, 1.0f, alpha);
    renderer_->submit_fx_quad(fd);
    WorldQuad b = q;
    b.center -= q.normal * 0.0004f;
    b.normal = -q.normal;
    b.right = -q.right;
    render::FxQuadDraw bd = fd;
    bd.model = b.model_matrix();
    bd.main_tex = face_down ? face : back;
    renderer_->submit_fx_quad(bd);
    if (card_core_mat_ >= 0 && alpha > 0.99f) {
        render::DrawItem core;
        core.mesh = mesh_mgr_->unit_box();
        // CardCoreScale (CH:95-100): 97 % of the card, grown by `rim` to the card plus 0.35 cm all round, where it lights in the
        // gold of the board's ready marks (CardRimGold, the same M_WarlokGlow instance).
        const float sc = q.width / kCardW;
        const float cw = glm::mix(q.width * 0.97f, q.width + 0.007f * sc, rim), ch = glm::mix(q.height * 0.97f, q.height + 0.007f * sc, rim);
        glm::mat4 m(1.0f);
        m[0] = glm::vec4(q.right * cw, 0.0f);
        m[1] = glm::vec4(q.up * ch, 0.0f);
        m[2] = glm::vec4(q.normal * 0.0006f, 0.0f);
        m[3] = glm::vec4(q.center, 1.0f);
        core.model = m;
        core.use_mesh_materials = true;
        core.material_overrides = single_mat(rim > 0.004f && board_fx_.frame[12] >= 0 ? board_fx_.frame[12] : card_core_mat_);
        renderer_->submit_mesh(core);
    }
}

// What dropping `card` on (bx, by) does: a number card onto your own monster fuses when the pair makes a hand; else it
// is summoned (face down in DEF when set); a trap is set; a spell is set, cast on your piece (J) or cast.
WarlokCore::FAction WarlokXrGame::card_drop_action(const WarlokCore::FCard& card, int bx, int by, bool* fuse) const {
    if (fuse) *fuse = false;
    const auto* occ = WarlokCore::PieceAt(duel_, bx, by);
    const bool allow_down = WarlokCore::GAllowFaceDown != 0;
    const bool down = allow_down && place_face_down_;
    const auto stance = (down && place_def_) ? WarlokCore::EStance::Def : WarlokCore::EStance::Atk;   // DEF only for a face-down card
    if (occ && occ->Owner == 0 && occ->Kind == WarlokCore::EPieceKind::Monster) {
        // A card let go on your own monster (PLAYS:80-125): a Summon onto its square, and the rules fuse the card into the
        // monster. (A Fuse of the monster's card with this one is refused: the monster's card isn't in the hand.) The
        // candidates in Unreal's order; the first clean play wins, a fusion that makes no hand is the fallback.
        const bool set_spell = allow_down && WarlokCore::IsSpellCard(card) && place_face_down_;
        const bool cast_card = (card.Rank == 12 || card.Rank == 14) && !set_spell;
        const bool fuse_down = down && !WarlokCore::IsTrapCard(card);
        TArray<WarlokCore::FAction> cand;
        if (WarlokCore::IsTrapCard(card)) cand.Add(WarlokCore::FAction::SetTrap(card.Id, bx, by));
        if (set_spell) cand.Add(WarlokCore::FAction::SetSpell(card.Id, bx, by));
        cand.Add(WarlokCore::FAction::Summon(card.Id, bx, by, fuse_down, stance));
        if (card.Rank == 11 && !set_spell) cand.Add(WarlokCore::FAction::Spell(card.Id, occ->Id));
        bool has_fallback = false;
        WarlokCore::FAction fallback;
        for (const auto& a : cand) {
            const auto r = WarlokCore::ApplyAction(duel_, a);
            if (!r.Ok()) continue;
            bool fused = false, failed = false;
            for (const auto& e : r.Events) {
                fused = fused || e.Kind == WarlokCore::EEventKind::Fusion;
                failed = failed || e.bFusionFailed;
            }
            if (failed && (cast_card || set_spell)) continue;   // a lone Q / A casts anywhere, a set spell goes on a square
            if (failed) { if (!has_fallback) { fallback = a; has_fallback = true; } continue; }
            if (fuse) *fuse = fused;
            return a;
        }
        if (has_fallback) return fallback;
    }
    if (WarlokCore::IsNumber(card)) return WarlokCore::FAction::Summon(card.Id, bx, by, down, stance);
    if (WarlokCore::IsTrapCard(card)) return WarlokCore::FAction::SetTrap(card.Id, bx, by);
    if (allow_down && place_face_down_) return WarlokCore::FAction::SetSpell(card.Id, bx, by);
    if (card.Rank == 11 && occ && occ->Owner == 0) return WarlokCore::FAction::Spell(card.Id, occ->Id);
    return WarlokCore::FAction::Spell(card.Id);
}

// What letting go of the carried card, or the fused stack, on (bx, by) does.
bool WarlokXrGame::carry_action(int bx, int by, WarlokCore::FAction& out, bool* fuse) const {
    if (fuse) *fuse = false;
    if (bx < 0 || by < 0 || bx >= 7 || by >= 7) return false;
    const auto& hand = duel_.Players[0].Hand;
    if (dragging_bundle_) {
        TArray<FString> cids;
        const WarlokCore::FCard* lone = nullptr;
        for (const auto& id : drawer_card_ids_) {
            for (const auto& c : hand) if (ui::fstr_to_utf8(c.Id) == id) { cids.Add(c.Id); lone = &c; }
        }
        if (cids.Num() == 0) return false;
        if (cids.Num() == 1 && lone) { out = card_drop_action(*lone, bx, by, fuse); return true; }
        const bool down = WarlokCore::GAllowFaceDown != 0 && place_face_down_;
        out = WarlokCore::FAction::Fuse(cids, bx, by, down, (down && place_def_) ? WarlokCore::EStance::Def : WarlokCore::EStance::Atk);
        if (fuse) *fuse = true;
        return true;
    }
    if (dragging_card_idx_ < 0 || dragging_card_idx_ >= hand.Num()) return false;
    out = card_drop_action(hand[dragging_card_idx_], bx, by, fuse);
    return true;
}

int WarlokXrGame::carry_target_kind(int bx, int by) const {
    WarlokCore::FAction act;
    bool fuse = false;
    if (!carry_action(bx, by, act, &fuse)) return -1;
    if (duel_.Current != 0 || !WarlokCore::ApplyAction(duel_, act).Ok()) return 3;
    if (rail_refuses_drop(bx, by, act, nullptr)) return 3;   // on rails only the lesson's own square (CH:1991 RailFilterPlays)
    if (fuse) return 2;
    return place_face_down_ ? 1 : 0;
}

// The red words over a square that won't take the held card, before it is let go (CH:2240-2248: the play's error).
std::string WarlokXrGame::carry_refusal(int bx, int by) const {
    WarlokCore::FAction act;
    if (!carry_action(bx, by, act, nullptr)) return {};
    if (duel_.Current != 0) return "RIVAL'S TURN";
    const auto res = WarlokCore::ApplyAction(duel_, act);
    std::string why;
    if (!res.Ok()) why = ui::fstr_to_utf8(res.Error.ToUpper());
    else rail_refuses_drop(bx, by, act, &why);
    return why;
}

// The held card (CH:1261-1304): up the hand from the pinch, facing the eye; 1.45 x when it is brought near to read.
WorldQuad WarlokXrGame::held_card_quad() const {
    WorldQuad cq;
    const glm::vec3 eye = fan_eye_;
    cq.normal = glm::normalize(eye - dragging_card_pos_);
    cq.up = ortho(glm::vec3(0.0f, 1.0f, 0.0f), cq.normal, glm::vec3(0.0f, 0.0f, -1.0f));
    cq.right = glm::normalize(glm::cross(cq.up, cq.normal));
    const float near = glm::length(eye - dragging_card_pos_) < 0.28f ? 1.45f : 1.0f;
    cq.width = kCardW * near;
    cq.height = kCardH * near;
    cq.center = dragging_card_pos_ + cq.up * (cq.height * 0.5f);
    return cq;
}

// Where to hold a card (the pinch at its foot) for its centre to be `up` metres over a square's middle: the square answers
// the held card's centre (CH:1947), and the card stands up from the fingers, leaning back to face the eye.
glm::vec3 WarlokXrGame::card_hold_over_square(int bx, int by, float up) const {
    const glm::vec3 c = board_square_world(bx, by, 0.0f) + glm::vec3(0.0f, up, 0.0f);
    const glm::vec3 n = glm::normalize(fan_eye_ - c);
    const glm::vec3 u = ortho(glm::vec3(0.0f, 1.0f, 0.0f), n, glm::vec3(0.0f, 0.0f, -1.0f));
    return c - u * (kCardH * 0.5f);
}

// A staged card lying in bed `slot` of the drawer (CH:185-211: five beds 5.5 table cm apart along the drawer, table size).
WorldQuad WarlokXrGame::bed_card_quad(int slot) const {
    const float a = glm::radians(-125.0f);
    const glm::vec2 u(std::cos(a) * side_sign(), std::sin(a));
    const float open = 0.36f * std::clamp(drawer_slide_, 0.0f, 1.0f);
    const float rr = 0.55f + open - 0.056f - (4.0f - static_cast<float>(slot)) * 0.055f;
    WorldQuad q;
    q.center = tm_world({ u.x * rr, u.y * rr, 0.638f + 0.016f });
    q.normal = glm::vec3(0.0f, 1.0f, 0.0f);
    q.up = tm_dir({ u.y, -u.x, 0.0f });
    q.right = glm::normalize(glm::cross(q.up, q.normal));
    q.width = kCardW * 14.0f / 20.3f;
    q.height = q.width * 1024.0f / 734.0f;
    return q;
}

int WarlokXrGame::staged_slot(const FString& card_id) const {
    if (drawer_card_ids_.empty()) return -1;
    const std::string id = ui::fstr_to_utf8(card_id);
    for (size_t s = 0; s < drawer_card_ids_.size(); ++s) if (drawer_card_ids_[s] == id) return static_cast<int>(s);
    return -1;
}

// A card on its way back to its place: from where it was let go to `home`, cubic out (sync_duel_visuals runs ret_t).
WorldQuad WarlokXrGame::card_glide(int hand_idx, const WorldQuad& home) const {
    if (hand_idx < 0 || hand_idx >= static_cast<int>(hand_vis_.size())) return home;
    const auto& v = hand_vis_[static_cast<size_t>(hand_idx)];
    if (v.ret_t >= 1.0f) return home;
    const float e = warlok::motion::evaluate(warlok::motion::Ease::OutCubic, v.ret_t);
    WorldQuad q;
    q.center = glm::mix(v.ret_from.center, home.center, e);
    q.normal = glm::normalize(glm::mix(v.ret_from.normal, home.normal, e) + glm::vec3(0.0f, 1e-5f, 0.0f));
    q.up = ortho(glm::mix(v.ret_from.up, home.up, e), q.normal, home.up);
    q.right = glm::normalize(glm::cross(q.up, q.normal));
    q.width = glm::mix(v.ret_from.width, home.width, e);
    q.height = glm::mix(v.ret_from.height, home.height, e);
    return q;
}

// The held card as it is drawn (HoldXf, CH:1281-1293; Layout's bHeld, 1360-1371): turned over about its upright axis for
// 0.18 s after a flip, from the side it showed (a fast start, a soft landing); turned sideways for a face-down DEF; and in its
// first 0.10 s settling from where it was picked into the hand (InterpEaseOut, exponent 2.5). `k`: the card of a bundle.
WorldQuad WarlokXrGame::held_pose(const WorldQuad& target, int k) const {
    WorldQuad q = target;
    if (held_flip_t_ < 0.18f) {
        const float e = 1.0f - std::pow(1.0f - std::clamp(held_flip_t_ / 0.18f, 0.0f, 1.0f), 3.0f);
        q.normal = glm::normalize(glm::angleAxis(glm::pi<float>() * (1.0f - e), q.up) * q.normal);
        q.right = glm::normalize(glm::cross(q.up, q.normal));
    }
    if (held_def_a_ > 0.0f) {
        const float e = 1.0f - std::pow(1.0f - std::clamp(held_def_a_, 0.0f, 1.0f), 3.0f);
        q.up = glm::normalize(glm::angleAxis(glm::half_pi<float>() * e, q.normal) * q.up);   // U = N x U at the end (CH:1291)
        q.right = glm::normalize(glm::cross(q.up, q.normal));
    }
    if (held_attach_ < 1.0f && k >= 0 && k < static_cast<int>(held_from_.size())) {
        const WorldQuad& f = held_from_[static_cast<size_t>(k)];
        const float w = 1.0f - std::pow(1.0f - std::clamp(held_attach_, 0.0f, 1.0f), 2.5f);
        const glm::quat qf = glm::quat_cast(glm::mat3(f.right, f.up, f.normal));
        const glm::quat qt = glm::quat_cast(glm::mat3(q.right, q.up, q.normal));
        const glm::mat3 r = glm::mat3_cast(glm::slerp(qf, qt, w));
        q.center = glm::mix(f.center, q.center, w);
        q.right = glm::normalize(r[0]);
        q.up = glm::normalize(r[1]);
        q.normal = glm::normalize(r[2]);
        q.width = glm::mix(f.width, q.width, w);
        q.height = glm::mix(f.height, q.height, w);
    }
    return q;
}

// Played (ResolveDrop, CH:1840-1849): each card flies from where it was let go to the square, a fifth of its size by the end.
void WarlokXrGame::spend_cards(const std::vector<WorldQuad>& from, const std::vector<render::TextureId>& faces, bool down, int bx, int by) {
    if (settings_.reduced_motion) return;   // straight to the board, as the 2D row
    for (size_t k = 0; k < from.size(); ++k) {
        SpentCard sc;
        sc.from = from[k];
        sc.to = board_square_world(bx, by, 0.02f);
        sc.face = k < faces.size() ? faces[k] : render::kInvalidTexture;
        sc.down = down;
        spent_cards_.push_back(sc);
    }
}

void WarlokXrGame::card_return_from(int hand_idx, const WorldQuad& from, bool face_down) {
    if (hand_idx < 0 || hand_idx >= static_cast<int>(hand_vis_.size())) return;
    auto& v = hand_vis_[static_cast<size_t>(hand_idx)];
    v.ret_from = from;
    v.ret_down = face_down;
    v.ret_t = settings_.reduced_motion ? 1.0f : 0.0f;
}

// Over a square (WarlokXRCardHand.cpp:784-845, 2259-2328): the ring 0.4 cm over the tile, the ghost card 1.1 table cm over
// it (turned for DEF), and a 0.5 cm tether from the card's foot down to it.
void WarlokXrGame::draw_carry_target(const glm::vec3& card_foot) {
    const int kind = carry_target_kind(hovered_bx_, hovered_by_);
    if (kind < 0) return;
    const glm::mat4 place = set_place();
    const glm::mat4 bue = board_ue();
    const float t = world_sec_;   // the duel world's clock: still while paused
    const glm::vec3 c((hovered_bx_ - 3) * 116.0f, (hovered_by_ - 3) * 116.0f, 12.5f);
    const int rk = kind == 2 ? 1 : kind == 3 ? 2 : 0;
    const float rs = 4.9f / 7.8f * 14.0f;
    render::DrawItem ring;
    ring.mesh = props_.ring;
    ring.model = ue::model(place, bue * ue::trs(c + glm::vec3(0.0f, 0.0f, 0.4f * 20.3f), glm::mat4(1.0f), glm::vec3(rs, rs, 14.0f)));
    ring.use_mesh_materials = true;
    ring.material_overrides = single_mat(carry_ring_mat_[rk]);
    ring.base_color = glm::vec4(1.0f, 1.0f, 1.0f, 1.6f + 0.5f * std::sin(7.0f * t));
    if (ring.mesh != render::kInvalidMesh) renderer_->submit_mesh(ring);
    const glm::vec3 gpos = c + glm::vec3(0.0f, 0.0f, 1.1f * 14.0f);
    render::DrawItem ghost;
    ghost.mesh = mesh_mgr_->unit_box();
    ghost.model = ue::model(place, bue * ue::trs(gpos, ue::rotator(0.0f, place_def_ ? 90.0f : 0.0f, 0.0f),
                                                 glm::vec3(0.58f * 116.0f, 0.82f * 116.0f, 0.08f * 14.0f) / 100.0f));
    ghost.use_mesh_materials = true;
    ghost.material_overrides = single_mat(ghost_mat_[kind]);
    ghost.glow_scale = 0.55f + 0.25f * std::sin(6.0f * t);
    renderer_->submit_mesh(ghost);
    const glm::vec3 a = card_foot;
    const glm::vec3 b = glm::vec3(place * ue::to_engine() * bue * glm::vec4(gpos, 1.0f));
    const float len = glm::length(b - a);
    if (len <= 0.005f) return;
    const glm::vec3 dir = (b - a) / len;
    const glm::vec3 ax = std::fabs(dir.y) < 0.99f ? glm::normalize(glm::cross(dir, glm::vec3(0, 1, 0))) : glm::vec3(1, 0, 0);
    const glm::vec3 az = glm::cross(ax, dir);
    glm::mat4 m(1.0f);
    m[0] = glm::vec4(ax * 0.005f, 0.0f);
    m[1] = glm::vec4(dir * len, 0.0f);
    m[2] = glm::vec4(az * 0.005f, 0.0f);
    m[3] = glm::vec4((a + b) * 0.5f, 1.0f);
    render::DrawItem teth;
    teth.mesh = mesh_mgr_->unit_cylinder();
    teth.model = m;
    teth.use_mesh_materials = true;
    teth.material_overrides = single_mat(ghost_mat_[kind]);
    teth.glow_scale = 1.5f + 0.35f * std::sin(6.0f * t);
    renderer_->submit_mesh(teth);
}

// The card rest pad, the decks on the felt, the fan and the carried card.
void WarlokXrGame::render_table_cards() {
    const glm::mat4 place = set_place();
    // SM_XRCardRest at Real(0.385, -0.543, 0.63), its +Y away from the seat (yaw -52.35), scale 14 (:53-57, 143-158).
    if (props_.card_rest != render::kInvalidMesh) {
        render::DrawItem cr;
        cr.mesh = props_.card_rest;
        cr.model = ue::model(place, ue::trs({ 0.385f * side_sign() * kTmUu, -0.543f * kTmUu, kSetFloorZ + 0.63f * kTmUu }, ue::rotator(0.0f, -52.35f * side_sign(), 0.0f),
                                            glm::vec3(14.0f)));
        cr.use_mesh_materials = true;
        renderer_->submit_mesh(cr);
    }
    // Decks (:974-1048): yours at (-0.59, -0.34), the rival's at (0.30, 0.625), a card 0.3 mm, the back on top.
    for (int side = 0; side < 2; ++side) {
        const int rem = duel_.Players[side].Deck.Num();
        if (rem <= 0) continue;
        const float hgt = rem * 0.0003f;
        const glm::vec3 base = tm_world(side == 0 ? glm::vec3(-0.59f * side_sign(), -0.34f, 0.63f) : glm::vec3(0.30f, 0.625f, 0.63f));
        const glm::vec3 up(0.0f, 1.0f, 0.0f);
        const glm::vec3 fwd = tm_dir({ 0.0f, side == 0 ? 1.0f : -1.0f, 0.0f });   // the card's top
        const glm::vec3 rgt = glm::normalize(glm::cross(fwd, up));
        render::DrawItem body;
        body.mesh = mesh_mgr_->unit_box();
        glm::mat4 m(1.0f);
        m[0] = glm::vec4(rgt * (kCardW * 0.97f), 0.0f);
        m[1] = glm::vec4(up * hgt, 0.0f);
        m[2] = glm::vec4(fwd * (kCardH * 0.97f), 0.0f);
        m[3] = glm::vec4(base + up * (hgt * 0.5f), 1.0f);
        body.model = m;
        body.mode = render::kMatPropPbr;
        body.base_color = { 0.55f, 0.50f, 0.40f, 1.0f };
        body.rough_scale = 0.8f;
        renderer_->submit_mesh(body);
        WorldQuad top;
        top.center = base + up * (hgt + 0.0002f);
        top.normal = up;
        top.up = fwd;
        top.right = glm::normalize(glm::cross(fwd, up));
        top.width = kCardW;
        top.height = kCardH;
        render::FxQuadDraw td;
        td.model = top.model_matrix();
        td.main_tex = card_back_w1_ != render::kInvalidTexture ? card_back_w1_ : card_faces_.card_back();
        td.mode = render::kFxUiQuad;
        renderer_->submit_fx_quad(td);
    }

    // The fan; a new card flies in from your deck's top (:1137-1149).
    const auto& hand = duel_.Players[0].Hand;
    const glm::vec3 deck_top = tm_world({ -0.59f * side_sign(), -0.34f, 0.63f }) + glm::vec3(0.0f, duel_.Players[0].Deck.Num() * 0.0003f + 0.01f, 0.0f);
    for (int i = 0; i < hand.Num(); ++i) {
        if (i == dragging_card_idx_) {
            // The held card (:1261-1304): up the hand from the pinch, facing the eye, the back up when it is set; turning
            // over, sideways for DEF and settling into the hand as held_pose has it.
            const WorldQuad cq = held_card_quad();
            draw_card_3d(held_pose(cq, 0), card_faces_.get_card_face(hand[i]), place_face_down_);
            draw_carry_target(cq.center - cq.up * (cq.height * 0.5f));
            continue;
        }
        // A staged card has left the fan (:1526, 1327): it lies in its bed, or is in the fused stack (duel_props.cpp).
        if (staged_slot(hand[i].Id) >= 0) continue;
        const bool sel = (i == selected_hand_idx_);
        const bool has_vis = i < static_cast<int>(hand_vis_.size());
        const float draw_e = has_vis ? warlok::motion::evaluate(warlok::motion::Ease::OutCubic, hand_vis_[static_cast<size_t>(i)].draw_t) : 1.0f;
        WorldQuad cq = hand_card_quad(i, hand.Num(), 0.0f, sel);
        cq.center = glm::mix(deck_top, cq.center, draw_e);
        // Let go where nothing took it, it glides back from the hand (never a jump), turning face-up half-way.
        cq = card_glide(i, cq);
        const bool back_up = draw_e < 0.5f || (has_vis && hand_vis_[static_cast<size_t>(i)].ret_down && hand_vis_[static_cast<size_t>(i)].ret_t < 0.35f);
        draw_card_3d(cq, card_faces_.get_card_face(hand[i]), back_up, 1.0f, has_vis ? hand_vis_[static_cast<size_t>(i)].rim : 0.0f);
    }
    // Cards played, on their way to their squares (Layout's Spent: the same turn, scale to 0.2, K 12), fading as they land.
    for (const SpentCard& sc : spent_cards_) {
        const float e = warlok::motion::evaluate(warlok::motion::Ease::OutCubic, std::clamp(sc.t, 0.0f, 1.0f));
        WorldQuad q = sc.from;
        q.center = glm::mix(sc.from.center, sc.to, e);
        q.width = sc.from.width * glm::mix(1.0f, 0.2f, e);
        q.height = sc.from.height * glm::mix(1.0f, 0.2f, e);
        const float a = sc.t < 0.7f ? 1.0f : std::max(0.0f, 1.0f - (sc.t - 0.7f) / 0.3f);
        if (sc.face != render::kInvalidTexture) draw_card_3d(q, sc.face, sc.down, a);
    }
}

} // namespace warlok::game
