// The duel's hands, both of them, on Unreal's structure (2026-12-05; docs/XR_PORT_AUDIT.md sections A and B, from
// Source/WarlokChessXR/WarlokXRPlayerController.cpp, WarlokXRCardHand.cpp and WarlokXRDuelControls.cpp).
//
// Unreal runs the left and the right hand through one path (UpdateHandInput, PC:3270-3487): each hand's pinch and fist
// press and let go on their own, and whatever a hand took is held by that hand and that gesture until that gesture opens
// (PC:2544, 3143; CH:1646-1656). A hand the tracker loses keeps its place and its grip for 0.35 s, then lets go where it is
// (PC:3399-3411), so nothing stays stuck to a hand that comes back. The fan rides the off hand and the other hand picks
// its cards (CH:713-721); pieces, the drawer, the hourglass and the turntable answer either hand.
//
// A frame: (1) read both hands, (2) what is held follows its hand, and is let go if its gesture has opened, (3) what a free
// hand is near lights or leans, (4) each hand's new pinch or fist, in Unreal's order (SelectPressed PC:2296-2510,
// GrabPressed PC:2563-2632).

#include "game/warlok_xr_game.h"
#include "game/ue_space.h"
#include "core/log.h"
#include "WarlokPlays.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace warlok::game {

namespace {

constexpr float kLostHoldSec = 0.35f;                               // warlok.XR.HandLostHoldSec (PC:165-167)
constexpr float kTile = 116.0f;                                     // uu a square
constexpr float kTileTop = 12.5f;                                   // the tile top in board space
constexpr float kUuPerM = 2030.0f;
constexpr float kPieceReach = 0.7f;                                 // warlok.XR.PieceReach, tiles sideways (PC:405-406)
constexpr float kPieceGrowTiles = 90.0f * (1.8f - 1.2f) / kTile;    // PieceGrowthUu at warlok.FigureScale 1.8 (PC:384-391)
constexpr float kMoveSnap = 0.55f;                                  // tiles: a carried piece's square (PC:2697)
constexpr float kCardSnap = 0.75f;                                  // warlok.XR.HandSnap: a held card's square (CH:66, 2185)
constexpr float kTmReal = 1400.0f / 2030.0f;                        // real metres in a table metre

float wrap180(float a) {
    while (a > 180.0f) a -= 360.0f;
    while (a <= -180.0f) a += 360.0f;
    return a;
}

// Palm facing (PC:3319-3331): the palm's outward normal against the way to the eye, -1 away .. +1 toward you.
float palm_facing(const DuelHand& d, const glm::vec3& eye) {
    const glm::vec3 n = d.palm_rot * glm::vec3(0.0f, -1.0f, 0.0f);
    return glm::dot(n, glm::normalize(eye - d.palm + glm::vec3(0.0f, 1e-6f, 0.0f)));
}

} // namespace

// The fan rides the left hand and the right picks (warlok.XR.HandSide 0); LEFT-HANDED mirrors them (CH:713-721).
int WarlokXrGame::fan_hand() const { return settings_.left_handed ? xr::kHandRight : xr::kHandLeft; }
int WarlokXrGame::pick_hand() const { return settings_.left_handed ? xr::kHandLeft : xr::kHandRight; }

// Both hands, as the duel reads them this frame. A hand out of the tracker's sight keeps its last place, its pinch and its
// fist for 0.35 s (a blink of the tracker drops nothing); after that it is gone and both have opened (PC:3390-3411).
void WarlokXrGame::update_duel_hands(const xr::XrFrameInput& input) {
    for (int h = 0; h < 2; ++h) {
        const xr::HandState& hs = input.hands[h];
        DuelHand& d = dh_[h];
        d.pinch_pressed = d.grasp_pressed = false;
        d.pinch_lag = hs.pinch_released_lag;
        d.grasp_lag = hs.grasp_released_lag;
        // A bare hand the tracker has lost is already ridden out on its last pose by the joint filter (hs.lost_sec, 0.4 s at
        // most), still "tracked" and still holding: that ride-out is the hold, as Heavenly Hollow has it ("the grace period
        // was the hold: no second one"), so its time counts here and the hand lets go at 0.35 s in all, not 0.4 + 0.35.
        const bool riding_out = hs.tracked && hs.lost_sec > 0.0f;
        if (hs.tracked && (!riding_out || (d.live && hs.lost_sec < kLostHoldSec))) {
            d.live = true;
            d.lost_t = riding_out ? hs.lost_sec : 0.0f;
            d.ctrl = !hs.is_hand_tracking;
            d.ray = input.pointer_rays;   // the desktop preview's mouse; a headset's hands and controllers touch (PC:538-541)
            d.tip = hs.joints_valid ? hs.index_tip : hs.pinch_pos;
            d.pinch = hs.pinch_pos;
            d.palm = hs.palm_pos;
            d.palm_rot = hs.palm_rot;
            d.aim_o = hs.aim_origin;
            d.aim_d = hs.aim_dir;
            d.pinch_down = hs.pinch_down;
            d.grasp_down = hs.grasp_down;
            d.pinch_s = hs.pinch_down ? std::max(hs.pinch_strength, hs.is_hand_tracking ? 0.0f : 1.0f) : hs.pinch_strength;
            d.pinch_pressed = hs.pinch_pressed;
            d.grasp_pressed = hs.grasp_pressed;
            continue;
        }
        d.lost_t = riding_out ? hs.lost_sec : d.lost_t + input.dt;
        if (d.live && d.lost_t >= kLostHoldSec) {
            const bool held = (card_hand_ == h && (dragging_card_idx_ >= 0 || dragging_bundle_)) || (piece_hand_ == h && !dragging_piece_id_.empty()) ||
                              drawer_hand_ == h || hg_hand_ == h || wheel_hand_ == h;
            if (held) WARLOK_LOG_INFO("INPUT hand %d lost for %.2f s: it lets go of what it held, where it is", h, d.lost_t);
            d.live = false;
            d.pinch_down = d.grasp_down = false;
        }
    }
}

// The square the hand's ray meets on the board (the desktop preview's mouse; a headset's hands and controllers have no ray:
// PC:397, 538-541, 2397).
bool WarlokXrGame::hand_ray_square(int h, int& x, int& y, glm::vec3* hit) const {
    const DuelHand& d = dh_[h];
    if (!d.live) return false;
    glm::vec3 at{};
    if (!ray_intersect_plane_y(Ray{ d.aim_o, d.aim_d }, table_origin().y + 0.012f, 2.5f, at)) return false;
    if (hit) *hit = at;
    return world_to_board_square(at, x, y);
}

// PickOwnPiece by reach (PC:423-465): the piece whose square the hand is nearest, within 0.7 tiles sideways, from 0.3 tiles
// under the tile top to 1.8 tiles plus the figures' growth above it. A pinch reaches from where the fingers meet, a fist
// from the palm (PC:468-482). Yours: only one you can take now (CanSelectPiece), and a fist only one that can still move.
const WarlokCore::FPiece* WarlokXrGame::piece_at_hand(int h, bool fist, bool rival, bool* refused) const {
    if (refused) *refused = false;
    const DuelHand& d = dh_[h];
    if (!d.live) return nullptr;
    const glm::vec3 hp = glm::vec3(glm::inverse(board_to_world()) * glm::vec4(fist ? d.palm : d.pinch, 1.0f));
    const float above = (hp.z - kTileTop) / kTile;
    if (above < -0.3f || above > 1.8f + kPieceGrowTiles) return nullptr;
    const WarlokCore::FPiece* best = nullptr;
    float best_d = 1e9f, refused_d = 1e9f;
    for (const auto& pc : duel_.Pieces) {
        if ((pc.Owner != 0) != rival) continue;
        const float dd = glm::length(glm::vec2(hp.x - (pc.X - 3) * kTile, hp.y - (pc.Y - 3) * kTile)) / kTile;
        if (dd > kPieceReach) continue;
        if (!rival && (!can_select_piece(pc) || (fist && !WarlokCore::CanAct(duel_, pc)))) { refused_d = std::min(refused_d, dd); continue; }
        if (dd < best_d) { best_d = dd; best = &pc; }
    }
    if (refused) *refused = !best && refused_d < 1e8f;
    return best;
}

// With a piece picked (not in the hand): the one of its squares the fingertip is at, no higher than 2.1 tiles plus the
// figures' growth over it, nearest in plan within 0.55 tiles (AimNearestSquare, PC:2684-2697).
bool WarlokXrGame::selected_piece_square(int h, int& x, int& y) const {
    const DuelHand& d = dh_[h];
    const auto* sp = selected_piece_id_.empty() ? nullptr : WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(selected_piece_id_));
    if (!d.live || !sp) return false;
    const glm::vec3 hp = glm::vec3(glm::inverse(board_to_world()) * glm::vec4(d.pinch, 1.0f));
    if ((hp.z - kTileTop) / kTile > 2.1f + kPieceGrowTiles) return false;
    float best = kMoveSnap;
    bool found = false;
    for (const auto& m : legal_moves_for(*sp)) {
        const float dd = glm::length(glm::vec2(hp.x - (m.X - 3) * kTile, hp.y - (m.Y - 3) * kTile)) / kTile;
        if (dd <= best) { best = dd; x = m.X; y = m.Y; found = true; }
    }
    return found;
}

// --- A frame ------------------------------------------------------------------------------------------------------------

void WarlokXrGame::handle_duel_input(const xr::XrFrameInput& input) {
    update_duel_hands(input);
    if (input.key_end_turn && duel_.Current == 0) {
        apply_player_action(WarlokCore::FAction::EndTurn());
        return;
    }
    // A controller's face buttons (OnEndTurn / OnTogglePosition, PC:2515-2529; IA_XR_EndTurn A or X, IA_XR_TogglePosition B or
    // Y): A or X ends your turn, a battle playing is skipped first; B or Y switches how the held card lands, or the picked
    // piece's stance (a face-down one flips).
    for (int h = 0; h < 2; ++h) {
        const xr::HandState& hs = input.hands[h];
        if (!hs.tracked) continue;
        if (hs.primary_pressed) { duel_end_turn_button(); return; }
        if (hs.secondary_pressed) { duel_switch_button(h); return; }
    }

    // A battle blocks the table; either hand's pinch held 0.5 s after its intro skips it (PC:2307-2315, 1691-1702).
    if (battle_.active && battle_.fight) {
        bool held = false;
        for (const DuelHand& d : dh_) held = held || (d.live && d.pinch_down);
        battle_.skip_hold = (held && battle_.t > battle_.intro) ? battle_.skip_hold + input.dt : 0.0f;
        if (battle_.skip_hold >= 0.5f) end_battle();
        return;
    }
    // On the rival's turn a pinch does nothing to their pace (Unreal has no such thing; XR_PORT_AUDIT A9).

    if (std::fabs(input.scroll_delta) > 0.01f) turntable_vel_ += input.scroll_delta * 1.4f;

    const auto& p0_hand = duel_.Players[0].Hand;
    // The desktop preview's number keys pick a fan card for the next click on a square. They are the only way a card is ever
    // "selected": no headset has them, and in XR a card let go off the board goes back to the fan (CH:1870-1881). On rails a
    // card the step doesn't want isn't picked this way either.
    if (input.quick_card_slot >= 0 && input.quick_card_slot < p0_hand.Num() &&
        !(selected_hand_idx_ != input.quick_card_slot && refuse_rail_pick(input.quick_card_slot, pick_hand()))) {
        selected_hand_idx_ = (selected_hand_idx_ == input.quick_card_slot) ? -1 : input.quick_card_slot;
        if (selected_hand_idx_ >= 0 && selected_hand_idx_ < p0_hand.Num()) {
            const auto& qc = p0_hand[selected_hand_idx_];
            place_face_down_ = WarlokCore::PlayStartsFaceDown(duel_, rails_on(), WarlokCore::IsTrapCard(qc), WarlokCore::IsSpellCard(qc), false);
            place_def_ = false;
        }
        selected_piece_id_.clear();
        duel_hud_dirty_ = true;
        if (audio_) audio_->play_sfx("S_UITick", 0.6f);
    }

    hovered_hand_idx_ = -1;
    hovered_bx_ = hovered_by_ = -1;
    carry_over_bx_ = carry_over_by_ = -1;
    fan_pick_idx_ = -1;
    // What was held and is gone by another road (a play made for the bot, a duel begun) is no hand's any more.
    if (!selected_piece_id_.empty() && !WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(selected_piece_id_))) selected_piece_id_.clear();
    if (!pending_spell_id_.empty() && (duel_.Current != 0 || !WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(pending_spell_id_)))) pending_spell_id_.clear();

    // 1. What a hand holds follows it, and is let go where it is once its gesture has opened or the hand is gone.
    update_card_carry(input);
    update_piece_carry(input);
    update_prop_holds(input);

    // 2. What a free hand is near: the open drawer fills itself, a fan card leans out, a piece shows its tag.
    update_hover_fill(input.dt);
    update_fan_hover(input);
    if (hovered_bx_ < 0 && dragging_piece_id_.empty() && dragging_card_idx_ < 0 && !dragging_bundle_) {
        for (int h : { pick_hand(), fan_hand() }) {
            const DuelHand& d = dh_[h];
            if (!d.live || hovered_bx_ >= 0 || drawer_hand_ == h || hg_hand_ == h || wheel_hand_ == h) continue;
            // the piece your hand is at, yours or theirs, whichever is nearer (PC:2238-2244)
            const auto* mine = piece_at_hand(h, false, false, nullptr);
            const auto* theirs = piece_at_hand(h, false, true, nullptr);
            const WarlokCore::FPiece* at = mine;
            if (theirs) {
                const glm::vec3 hp = glm::vec3(glm::inverse(board_to_world()) * glm::vec4(d.pinch, 1.0f));
                auto plan = [&](const WarlokCore::FPiece& p) { return glm::length(glm::vec2(hp.x - (p.X - 3) * kTile, hp.y - (p.Y - 3) * kTile)); };
                if (!mine || plan(*theirs) < plan(*mine)) at = theirs;
            }
            int rx = -1, ry = -1;
            if (at) { hovered_bx_ = at->X; hovered_by_ = at->Y; }
            else if (d.ray && hand_ray_square(h, rx, ry, nullptr)) { hovered_bx_ = rx; hovered_by_ = ry; }
        }
    }

    // 3. Each hand's new pinch or fist.
    for (int h : { pick_hand(), fan_hand() }) {
        const DuelHand& d = dh_[h];
        if (!d.live) continue;
        if (d.pinch_pressed) duel_hand_pressed(h, false, input);
        else if (d.grasp_pressed) duel_hand_pressed(h, true, input);
    }
}

// --- A held card, or the fused stack -------------------------------------------------------------------------------------

void WarlokXrGame::update_card_carry(const xr::XrFrameInput& input) {
    const auto& p0_hand = duel_.Players[0].Hand;
    if (dragging_card_idx_ >= p0_hand.Num()) dragging_card_idx_ = -1;
    if (dragging_card_idx_ < 0 && !dragging_bundle_) return;
    DuelHand& d = dh_[card_hand_];

    // It rides the hand (CH:1261-1304), and stays where the hand was while the tracker has lost it. The desktop mouse's: on
    // its ray.
    int ray_x = -1, ray_y = -1;
    glm::vec3 board_hit{};
    const bool on_ray = d.ray && hand_ray_square(card_hand_, ray_x, ray_y, &board_hit);
    if (d.live) {
        if (!d.ray) {
            // a fist's card rides the palm (CH:1755 bHoldGrip); a pinch's the fingers while they are firmly closed, then the palm
            // from where they were as they open (card_firm_pos_)
            if (card_fist_ || d.pinch_s >= 0.9f) {
                dragging_card_pos_ = card_fist_ ? d.palm : d.pinch;
                card_firm_pos_ = dragging_card_pos_;
                card_firm_palm_ = d.palm;
            } else {
                dragging_card_pos_ = card_firm_pos_ + (d.palm - card_firm_palm_);   // opening, or let go this frame
            }
        }
        else {
            glm::vec3 at{};
            const bool hit_plane = ray_intersect_plane_y(Ray{ d.aim_o, d.aim_d }, table_origin().y + 0.012f, 2.5f, at);
            dragging_card_pos_ = hit_plane ? at + glm::vec3(0.0f, 0.055f, 0.0f) : d.pinch + glm::vec3(0.0f, 0.02f, 0.0f);
        }
    }

    // The square under it (CH:1943-1952, 2182-2248): the play window is from 4 cm under the tile tops to 34 cm (plus the
    // figures' growth, 2.7 cm) over them, measured at the held card's centre, over the squares or within 0.9 of a tile of their
    // edge. Only a square that takes the card snaps, within 0.75 tiles; on rails that is the lesson's own (carry_target_kind).
    // Over a square that won't take it, that square says why in red before the card is let go.
    {
        const glm::vec3 centre = dragging_bundle_ ? bundle_card_quad(0, 1).center : held_card_quad().center;
        const glm::vec3 hp = glm::vec3(glm::inverse(board_to_world()) * glm::vec4(centre, 1.0f));
        const float above_m = (hp.z - kTileTop) / kUuPerM;
        const float half = 3.5f * kTile + 0.9f * kTile;
        if (above_m > -0.04f && above_m < 0.34f + 90.0f * (1.8f - 1.2f) / kUuPerM && std::fabs(hp.x) < half && std::fabs(hp.y) < half) {
            float best = kCardSnap;
            for (int y = 0; y < 7; ++y) for (int x = 0; x < 7; ++x) {
                const float dd = glm::length(glm::vec2(hp.x - (x - 3) * kTile, hp.y - (y - 3) * kTile)) / kTile;
                if (dd < best && carry_target_kind(x, y) != 3) { best = dd; hovered_bx_ = x; hovered_by_ = y; }
            }
            if (hovered_bx_ < 0) {
                const int tx = static_cast<int>(std::lround(hp.x / kTile)) + 3, ty = static_cast<int>(std::lround(hp.y / kTile)) + 3;
                if (tx >= 0 && tx < 7 && ty >= 0 && ty < 7) { carry_over_bx_ = tx; carry_over_by_ = ty; }
            }
        }
        if (hovered_bx_ < 0 && on_ray) { hovered_bx_ = ray_x; hovered_by_ = ray_y; }   // the mouse's ray may point at any square
    }

    // By the fan (NearFan, CH:1892-1898, 2159-2169): it has no square there; let go, it goes back into the hand. A low tick
    // and a tap in the hand as it gets there. And the snap's tick (CH:2240-2244): a new square under the card.
    {
        const bool back = card_near_fan();
        if (back && !card_back_zone_) {
            if (audio_) audio_->play_sfx("S_UITick", 0.3f, 0.9f);
            if (xr_session_) xr_session_->trigger_haptic(card_hand_, 0.3f, 20.0f);
        }
        card_back_zone_ = back;
        if (back) hovered_bx_ = hovered_by_ = carry_over_bx_ = carry_over_by_ = -1;
        if (hovered_bx_ >= 0 && (hovered_bx_ != card_snap_x_ || hovered_by_ != card_snap_y_)) {
            ++snap_ticks_;
            if (audio_) audio_->play_sfx("S_UITick", 0.3f, 1.5f);
            if (xr_session_) xr_session_->trigger_haptic(card_hand_, 0.3f, 15.0f);
        }
        card_snap_x_ = hovered_bx_;
        card_snap_y_ = hovered_by_;
    }

    // It turns over with the holding hand: the palm away, then toward you within 0.7 s (CH:1710-1733).
    // In Run v2 (GAllowFaceDown == 0), only traps set face-down and monsters/spells always play face-up, so natural wrist
    // motion while carrying a card never flips place_face_down_ or blocks the play.
    if (WarlokCore::GAllowFaceDown && d.live && d.lost_t <= 0.0f) {
        const float f = palm_facing(d, input.head.pos);
        if (f < -0.35f) palm_away_t_ = 0.0f;
        else palm_away_t_ += input.dt;
        const WarlokCore::FCard* card = dragging_card_idx_ >= 0 ? &p0_hand[dragging_card_idx_] : nullptr;
        if (f > 0.35f && palm_away_t_ < 0.7f) {
            palm_away_t_ = 99.0f;
            if (card && WarlokCore::IsTrapCard(*card)) {
                if (xr_session_) xr_session_->trigger_haptic(card_hand_, 0.6f, 80.0f);   // a trap is always set face-down
            } else {
                place_face_down_ = !place_face_down_;
                if (!place_face_down_) place_def_ = false;
                if (audio_) audio_->play_sfx("S_CardPlace", 0.35f, place_face_down_ ? 0.9f : 1.15f);
            }
        }
    }

    tick_held_card(input.dt);

    // Let go: the pinch or the fist that took it has opened (CH:1646-1656, bGrip == bHoldGrip), or the hand has been out of
    // sight for 0.35 s (PC:3407-3411).
    if (!d.live || !(card_fist_ ? d.grasp_down : d.pinch_down)) let_go_card();
}

// NearFan (CH:1892-1898): the held card's centre within 12 cm of the middle of the fan (its pivot plus the fan's radius).
bool WarlokXrGame::card_near_fan() const {
    if (dragging_card_idx_ < 0 && !dragging_bundle_) return false;
    const glm::vec3 centre = dragging_bundle_ ? bundle_card_quad(0, 1).center : held_card_quad().center;
    return glm::length(centre - (fan_.pivot + fan_.u * 0.086f)) < 0.12f;
}

// The held card's or stack's plays, square by square, from the rules' own planner (WarlokPlays.h PlanPlays, as CH:2050-2082
// ComputePlays): what Unreal lights. A play that goes off wherever it is let go (a lone Q or A, a stack that fails on one)
// lights nothing (CH:2096-2098).
const std::array<int8_t, 49>& WarlokXrGame::held_plan() {
    const auto& hand = duel_.Players[0].Hand;
    TArray<FString> ids;
    if (dragging_bundle_) {
        for (const auto& id : drawer_card_ids_) {
            for (const auto& c : hand) if (ui::fstr_to_utf8(c.Id) == id) ids.Add(c.Id);
        }
    } else {
        const int idx = dragging_card_idx_ >= 0 ? dragging_card_idx_ : selected_hand_idx_;
        if (idx >= 0 && idx < hand.Num()) ids.Add(hand[idx].Id);
    }
    std::string key = std::to_string(duel_action_count_) + "/" + std::to_string(duel_.Turn) + "/" + std::to_string(duel_.Current) +
                      (place_face_down_ ? "s" : "u") + (place_def_ ? "d" : "a");
    for (const auto& id : ids) key += ":" + ui::fstr_to_utf8(id);
    if (key == held_plan_key_) return held_plan_;
    held_plan_key_ = key;
    held_plan_.fill(-1);
    if (ids.Num() == 0 || duel_.Current != 0) return held_plan_;
    const auto plan = WarlokCore::PlanPlays(duel_, ids, place_def_, place_face_down_, true);
    int lit = 0;
    for (const auto& kv : plan.Plays) {
        if (kv.Value.bAnywhere || kv.Key.X < 0 || kv.Key.X >= 7 || kv.Key.Y < 0 || kv.Key.Y >= 7) continue;
        const bool host = WarlokCore::PieceAt(duel_, kv.Key.X, kv.Key.Y) != nullptr;
        held_plan_[static_cast<size_t>(kv.Key.Y * 7 + kv.Key.X)] = kv.Value.bFailed ? 2 : (kv.Value.bFusion && host ? 1 : 0);
        ++lit;
    }
    WARLOK_LOG_INFO("WARLOK_XRHAND plays %s: %d squares%s (%.2f ms)", key.c_str(), lit, plan.bAnyPlay ? " + cast" : "", plan.Ms);
    return held_plan_;
}

// ResolveDrop (CH:1823-1882), where the card is: over a bed of the open drawer it is staged, over a square that takes it it is
// played, anywhere else it goes back where it came from (the fan; the stack back over the drawer).
void WarlokXrGame::let_go_card() {
    const auto& p0_hand = duel_.Players[0].Hand;
    if (dragging_bundle_) {
        WarlokCore::FAction act;
        const int bx = hovered_bx_, by = hovered_by_;
        const bool aimed = hovered_bx_ >= 0 && carry_action(hovered_bx_, hovered_by_, act, nullptr);   // while still carrying
        const int n = static_cast<int>(drawer_card_ids_.size());
        std::vector<WorldQuad> let_go;
        std::vector<render::TextureId> faces;
        for (int k = 0; k < n; ++k) {
            let_go.push_back(held_pose(bundle_card_quad(k, n), k));   // where it is, as it is drawn
            const int i = [&]() { for (int32 j = 0; j < p0_hand.Num(); ++j) if (ui::fstr_to_utf8(p0_hand[j].Id) == drawer_card_ids_[static_cast<size_t>(k)]) return static_cast<int>(j); return -1; }();
            faces.push_back(i >= 0 ? card_faces_.get_card_face(p0_hand[i]) : render::kInvalidTexture);
        }
        const std::vector<std::string> ids = drawer_card_ids_;
        const bool was_down = place_face_down_;
        // Brought back to the fan, or let go within 16 cm of its pivot, the bundle goes into your hand (ResolveDrop, CH:1824,
        // 1871-1877); anywhere else it goes back to the drawer.
        const bool to_hand = card_near_fan() || glm::length(bundle_card_quad(0, 1).center - fan_.pivot) < 0.16f;
        dragging_bundle_ = false;
        if (!to_hand && aimed && duel_.Current == 0 && apply_player_action(act)) {
            drawer_card_ids_.clear();
            fusion_stack_ready_ = false;
            drawer_open_ = false;
            spend_cards(let_go, faces, was_down, bx, by);
        } else if (to_hand) {
            drawer_card_ids_.clear();
            fusion_stack_ready_ = false;
            for (int k = 0; k < n; ++k) {
                for (int i = 0; i < p0_hand.Num(); ++i) {
                    if (ui::fstr_to_utf8(p0_hand[i].Id) == ids[static_cast<size_t>(k)]) card_return_from(i, let_go[static_cast<size_t>(k)], was_down);
                }
            }
            if (audio_) audio_->play_sfx("S_UIBack", 0.35f, 1.1f);
            WARLOK_LOG_INFO("INPUT the drawer's %d card%s brought back to the fan: back into your hand", n, n == 1 ? "" : "s");
            duel_hud_dirty_ = true;
        } else {
            // No square took it: back over the drawer (CH:1870-1881), each card gliding from the hand to its place in the
            // stack, never a jump.
            for (int k = 0; k < n; ++k) {
                for (int i = 0; i < p0_hand.Num(); ++i) {
                    if (ui::fstr_to_utf8(p0_hand[i].Id) == ids[static_cast<size_t>(k)]) card_return_from(i, let_go[static_cast<size_t>(k)], was_down);
                }
            }
            if (audio_) audio_->play_sfx("S_UIBack", 0.35f, 1.1f);
        }
        return;
    }
    if (dragging_card_idx_ < 0 || dragging_card_idx_ >= p0_hand.Num()) { dragging_card_idx_ = -1; return; }
    const auto card = p0_hand[dragging_card_idx_];
    const int d_idx = dragging_card_idx_;
    const WorldQuad let_go = held_pose(held_card_quad(), 0);   // where it is let go, as drawn: it glides from here to wherever it goes
    const bool was_down = place_face_down_;
    const bool near_fan = card_near_fan();   // brought back to the fan: always home (ResolveDrop, CH:1824)
    dragging_card_idx_ = -1;

    // Near a bed of the open drawer: staged for a fusion (CH:1855-1869, 1899-1917; 14 cm, at most 5).
    if (drawer_open_ || drawer_slide_ > 0.0f) {
        float nearest = 1e9f;
        for (int k = 0; k < 5; ++k) nearest = std::min(nearest, glm::length(bed_card_quad(k).center - dragging_card_pos_));
        WARLOK_LOG_INFO("INPUT card %s let go with the drawer %s (%.0f %% out), %zu staged, %.1f cm from the nearest bed",
                        ui::fstr_to_utf8(card.Id).c_str(), drawer_open_ ? "open" : "shut", drawer_slide_ * 100.0f,
                        drawer_card_ids_.size(), nearest * 100.0f);
    }
    if (drawer_slide_ >= 0.9f && !near_fan) {
        const float a = glm::radians(-125.0f);
        const glm::vec2 u(std::cos(a) * side_sign(), std::sin(a));
        const float open = 0.36f * drawer_slide_;
        for (int k = 0; k < 5; ++k) {
            const float rr = 0.55f + open - 0.056f - (4.0f - k) * 0.055f;
            const glm::vec3 bed = tm_world({ u.x * rr, u.y * rr, 0.654f });
            if (std::min(glm::length(bed - dragging_card_pos_), glm::length(bed - let_go.center)) > 0.14f) continue;
            const std::string cid = ui::fstr_to_utf8(card.Id);
            if (std::find(drawer_card_ids_.begin(), drawer_card_ids_.end(), cid) != drawer_card_ids_.end()) break;
            if (drawer_card_ids_.size() >= 5) { toast("THE DRAWER HOLDS 5 CARDS."); break; }
            drawer_card_ids_.push_back(cid);
            card_return_from(d_idx, let_go, false);   // it slides from the hand into its bed
            if (audio_) audio_->play_sfx("S_CardPlace", 0.6f);
            return;
        }
    }
    // Dropped onto 7x7 board square? (A hand only ever has a square that takes the card under it: on rails the lesson's own.
    // The action's own check stays for a controller's ray, which can point at any square.)
    if (hovered_bx_ >= 0 && hovered_by_ >= 0 && duel_.Current == 0 && !near_fan) {
        const int bx = hovered_bx_, by = hovered_by_;
        const render::TextureId face = card_faces_.get_card_face(card);
        if (apply_player_action(card_drop_action(card, bx, by, nullptr))) {
            spend_cards({ let_go }, { face }, was_down, bx, by);   // it flies to its square (CH:1840-1849)
            return;
        }
    }
    // Nowhere that takes it: back where it came from (CH:1870-1881), gliding from the hand to its place in the fan. XR has
    // no "selected" card: the next pinch on the board is about the board.
    card_return_from(d_idx, let_go, was_down);
    ++return_sounds_;
    if (audio_) audio_->play_sfx("S_UIBack", 0.35f, 1.1f);   // the return (CH:1879)
    duel_hud_dirty_ = true;
}

// The free hand's pinch while a card is held (ToggleStance, CH:1658-1688): a face-down card sideways for defence and back; a
// J / Q / A set or cast; a trap stays set. A face-up monster plays in attack: turn the holding hand over first.
void WarlokXrGame::toggle_held_stance(int by_hand) {
    const auto& p0_hand = duel_.Players[0].Hand;
    const WarlokCore::FCard* card = (dragging_card_idx_ >= 0 && dragging_card_idx_ < p0_hand.Num()) ? &p0_hand[dragging_card_idx_] : nullptr;
    if (!WarlokCore::GAllowFaceDown) {
        // Run v2: traps stay set face-down; monsters, fusions, and spells always play face-up (DEF is switched on the board).
        place_face_down_ = card && WarlokCore::IsTrapCard(*card);
        place_def_ = false;
        if (audio_) audio_->play_sfx("S_UIBack", 0.35f);
        if (xr_session_) xr_session_->trigger_haptic(by_hand, 0.25f, 25.0f);
        return;
    }
    if (card && WarlokCore::IsSpellCard(*card)) place_face_down_ = !place_face_down_;
    else if (card && WarlokCore::IsTrapCard(*card)) place_face_down_ = true;
    else if (place_face_down_) place_def_ = !place_def_;
    else if (audio_) audio_->play_sfx("S_UIBack", 0.4f);   // face-up plays in ATK
    if (audio_) audio_->play_sfx("S_UITick", 0.5f, place_def_ ? 0.8f : place_face_down_ ? 0.95f : 1.2f);
    if (xr_session_) xr_session_->trigger_haptic(by_hand, 0.35f, 30.0f);
}

// --- A carried piece -----------------------------------------------------------------------------------------------------

// BeginCarry (PC:2634-2671): it is picked (its squares light), and it comes up 1.5 cm keeping the offset it had from the
// fingers, or from the palm in a fist. A rival's piece is only lifted to look at.
void WarlokXrGame::begin_piece_carry(const WarlokCore::FPiece& p, int h, bool fist, bool look) {
    const DuelHand& d = dh_[h];
    const std::string pid = ui::fstr_to_utf8(p.Id);
    glm::vec3 at = board_square_world(p.X, p.Y, 0.0f);
    if (auto it = piece_vis_.find(pid); it != piece_vis_.end()) at = it->second.pos;
    const glm::vec3 hp = fist ? d.palm : d.pinch;
    dragging_piece_id_ = pid;
    piece_hand_ = h;
    piece_fist_ = fist;
    piece_look_ = look;
    piece_offset_ = at - hp + glm::vec3(0.0f, 0.015f, 0.0f);
    piece_pick_at_ = hp;
    piece_firm_pos_ = hp;
    piece_firm_palm_ = d.palm;
    piece_held_t_ = 0.0f;
    piece_snap_x_ = piece_snap_y_ = -1;
    piece_turn_side_ = 0;
    piece_turn_left_ = -1.0f;
    piece_filter_ = false;
    dragging_piece_pos_ = d.ray ? board_square_world(p.X, p.Y, 0.04f) : hp + piece_offset_;
    piece_was_picked_ = !look && selected_piece_id_ == pid;
    if (!look) selected_piece_id_ = pid;   // SelectPiece: it stays picked after it is set back down (PC:2643)
    selected_hand_idx_ = -1;
    pending_spell_id_.clear();
    // Its card shows while you hold it (PC:2655-2668): a rival's in front of you, a piece of yours raised over the board's far
    // edge so it never hides the squares you carry it to (playtest 10). A rival's already open stays as it is (bLookWasOpen).
    piece_look_was_open_ = look && inspecting(pid);
    if (!piece_look_was_open_) inspect_piece(&p, !look);
    if (audio_) audio_->play_sfx("S_UITick", 0.7f);
    if (xr_session_) xr_session_->trigger_haptic(h, 0.6f, 40.0f);
    duel_hud_dirty_ = true;
    if (bot_.active) {
        WARLOK_LOG_INFO("INPUT piece %s at (%d, %d) taken by hand %d (%s)%s", pid.c_str(), p.X, p.Y, h, fist ? "a fist" : "a pinch",
                        look ? ", a rival's: to look at" : "");
    }
}

void WarlokXrGame::update_piece_carry(const xr::XrFrameInput& input) {
    if (dragging_piece_id_.empty()) return;
    const auto* cp = WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(dragging_piece_id_));
    if (!cp) {   // it left the board under the hand
        dragging_piece_id_.clear();
        piece_look_ = false;
        return;
    }
    DuelHand& d = dh_[piece_hand_];
    if (d.lost_t <= 0.0f) piece_held_t_ += input.dt;

    // It rides the hand with the offset it came up with, never lower than a centimetre over the tiles, at any height
    // (UpdateGrab, PC:3026-3044); where the hand was, while the tracker has lost it. The desktop mouse's: on its ray.
    int ray_x = -1, ray_y = -1;
    bool on_ray = false;
    if (d.live) {
        if (!d.ray) {
            glm::vec3 hp{};
            if (piece_fist_ || d.pinch_s >= 0.9f) {
                hp = piece_fist_ ? d.palm : d.pinch;
                piece_firm_pos_ = hp;
                piece_firm_palm_ = d.palm;
            } else {
                hp = piece_firm_pos_ + (d.palm - piece_firm_palm_);
            }
            glm::vec3 raw = hp + piece_offset_;
            raw.y = std::max(raw.y, board_square_world(cp->X, cp->Y, 0.0f).y + 0.01f);
            // Through the carry's One Euro filter (PC:3034-3043): 2.5 Hz at rest so a still hand's jitter doesn't shake the
            // figure, opening 0.3 Hz for each cm/s so it keeps up with a hand that moves; a jump of 40 cm starts it again.
            if (!piece_filter_ || input.dt <= 1e-4f || glm::length(piece_f_ - raw) > 0.40f) {
                piece_f_ = raw;
                piece_df_ = glm::vec3(0.0f);
                piece_filter_ = true;
            } else {
                auto alpha = [&](float hz) { return 1.0f / (1.0f + (1.0f / (6.2831853f * hz)) / input.dt); };
                piece_df_ = glm::mix(piece_df_, (raw - piece_f_) / input.dt * 100.0f, alpha(1.0f));   // cm/s
                piece_f_ = glm::mix(piece_f_, raw, alpha(2.5f + 0.3f * glm::length(piece_df_)));
            }
            dragging_piece_pos_ = piece_f_;
        } else {
            glm::vec3 at{};
            on_ray = hand_ray_square(piece_hand_, ray_x, ray_y, &at);
            const bool hit_plane = ray_intersect_plane_y(Ray{ d.aim_o, d.aim_d }, table_origin().y + 0.012f, 2.5f, at);
            dragging_piece_pos_ = hit_plane ? at + glm::vec3(0.0f, 0.045f, 0.0f) : d.pinch;
        }
    }

    // The square under it that takes it: the nearest of its squares in plan, within 0.55 tiles, whatever the height (PC:2684-
    // 2697). On rails the step's square alone (legal_moves_for). A set J also goes on one of your monsters, 0.8 tiles
    // (PC:2723-2732). A rival's piece lifted to look at goes nowhere.
    piece_snap_x_ = piece_snap_y_ = -1;
    if (!piece_look_ && duel_.Current == 0) {
        const glm::vec3 hp = glm::vec3(glm::inverse(board_to_world()) * glm::vec4(dragging_piece_pos_, 1.0f));
        auto plan = [&](int x, int y) { return glm::length(glm::vec2(hp.x - (x - 3) * kTile, hp.y - (y - 3) * kTile)) / kTile; };
        const bool set_jack = cp->Kind == WarlokCore::EPieceKind::Spell && cp->bHasCard && cp->Card.Rank == 11;
        float best = set_jack ? 0.8f : kMoveSnap;
        for (const auto& m : legal_moves_for(*cp)) {
            const float dd = plan(m.X, m.Y);
            if (dd <= best) { best = dd; piece_snap_x_ = m.X; piece_snap_y_ = m.Y; }
        }
        if (set_jack) {
            for (const auto* mon : WarlokCore::MonstersOf(duel_, 0)) {
                const float dd = plan(mon->X, mon->Y);
                if (dd <= best) { best = dd; piece_snap_x_ = mon->X; piece_snap_y_ = mon->Y; }
            }
            if (plan(cp->X, cp->Y) <= best) piece_snap_x_ = piece_snap_y_ = -1;   // hardly moved: it stays put
        }
        if (piece_snap_x_ < 0 && on_ray) { piece_snap_x_ = ray_x; piece_snap_y_ = ray_y; }
    }
    hovered_bx_ = piece_snap_x_;
    hovered_by_ = piece_snap_y_;

    // What a fight there would do, on the HUD.
    std::string new_preview;
    if (hovered_bx_ >= 0 && hovered_by_ >= 0) {
        const auto* def = WarlokCore::PieceAt(duel_, hovered_bx_, hovered_by_);
        if (def && def->Owner != cp->Owner) {
            const int aval = WarlokCore::EffectiveAtkAt(duel_, *cp, hovered_bx_, hovered_by_);
            if (def->Kind == WarlokCore::EPieceKind::Leader) {
                char pb[96]; std::snprintf(pb, sizeof(pb), "DIRECT STRIKE: -%d RIVAL CHIPS", aval);
                new_preview = pb;
            } else if (!WarlokCore::IsHiddenFrom(*def, 0)) {
                const bool def_stance = (def->Stance == WarlokCore::EStance::Def);
                const int dval = def_stance ? WarlokCore::EffectiveDef(duel_, *def) : WarlokCore::EffectiveAtk(duel_, *def);
                auto out = WarlokCore::ResolveCombat(aval, dval, def_stance);
                char pb[96];
                if (out.bDefenderDies && !out.bAttackerDies)
                    std::snprintf(pb, sizeof(pb), "CLASH PREVIEW: WIN (%d vs %d, -%d RIVAL)", aval, dval, out.DefenderOwnerDamage);
                else if (out.bAttackerDies && !out.bDefenderDies)
                    std::snprintf(pb, sizeof(pb), "CLASH PREVIEW: LOSE (%d vs %d, -%d YOURS)", aval, dval, out.AttackerOwnerDamage);
                else
                    std::snprintf(pb, sizeof(pb), "CLASH PREVIEW: TRADE (%d vs %d)", aval, dval);
                new_preview = pb;
            } else {
                new_preview = "CLASH PREVIEW: ATTACK FACE-DOWN CARD";
            }
        } else if (def && def->Owner == 0 && cp->Kind == WarlokCore::EPieceKind::Leader && def->Id != cp->Id) {
            new_preview = "DROP TWICE TO CRUSH OWN UNIT";
        }
    }
    if (new_preview != battle_preview_text_) {
        battle_preview_text_ = new_preview;
        duel_hud_dirty_ = true;
    }

    // Turn the carrying hand over (the palm away, then to you within 0.7 s) and a face-down piece flips face-up, a set spell
    // casts: the held card's gesture (UpdateGrab, PC:3049-3088). Free, before or after its move. A set J with more than one
    // monster of yours asks which: it leaves the hand and the next pinch picks (TryFlipSelectedSpell, PC:2794-2813).
    if (!piece_look_ && d.live && d.lost_t <= 0.0f && !d.ray && duel_.Current == 0) {
        const float f = palm_facing(d, input.head.pos);
        const int side = f > 0.35f ? 1 : (f < -0.35f ? -1 : 0);
        if (side == 0) {
            if (piece_turn_side_ != 0 && piece_turn_left_ < 0.0f) piece_turn_left_ = elapsed_sec_;
        } else {
            const bool flip = piece_turn_side_ == -1 && side == 1 && (piece_turn_left_ < 0.0f || elapsed_sec_ - piece_turn_left_ <= 0.7f);
            piece_turn_side_ = side;
            piece_turn_left_ = -1.0f;
            if (flip && cp->Owner == 0) {
                const FString id = cp->Id;
                if (cp->Kind == WarlokCore::EPieceKind::Spell) {
                    const auto mons = cp->bHasCard && cp->Card.Rank == 11 ? WarlokCore::MonstersOf(duel_, 0) : TArray<const WarlokCore::FPiece*>{};
                    // it leaves the hand: the cast plays where it lay (PC:3070-3080)
                    if (auto pv = piece_vis_.find(dragging_piece_id_); pv != piece_vis_.end()) {
                        pv->second.pos = pv->second.start_pos = dragging_piece_pos_;
                        pv->second.move_t = 0.0f;
                        pv->second.move_dur = settings_.reduced_motion ? 0.01f : 0.2f;
                    }
                    const std::string pid = dragging_piece_id_;
                    dragging_piece_id_.clear();
                    battle_preview_text_.clear();
                    hovered_bx_ = hovered_by_ = -1;
                    if (mons.Num() > 1) {
                        pending_spell_id_ = pid;
                        toast(ui::fstr_to_utf8(WarlokCore::RoyalCardName(cp->Card).ToUpper()) + ": PINCH YOUR MONSTER");
                        WARLOK_LOG_INFO("INPUT set J %s turned over: pick a monster (%d)", pid.c_str(), mons.Num());
                    } else {
                        const FString target = mons.Num() == 1 ? mons[0]->Id : FString();
                        apply_player_action(WarlokCore::FAction::Flip(id, target));
                        selected_piece_id_.clear();
                    }
                    duel_hud_dirty_ = true;
                    return;
                }
                if (cp->bFaceDown) {
                    WARLOK_LOG_INFO("INPUT carried %s turned over: it flips face-up", dragging_piece_id_.c_str());
                    apply_player_action(WarlokCore::FAction::Flip(id));
                    if (dragging_piece_id_.empty() || !WarlokCore::FindPiece(duel_, id)) return;
                }
            }
        }
    }

    // Let go: the gesture that took it has opened (a pinch: PC:2544; a fist: PC:3143), or the hand has been out of sight for
    // 0.35 s (PC:3407-3411).
    if (!d.live || !(piece_fist_ ? d.grasp_down : d.pinch_down)) drop_carried_piece();
}

// DropCarried (PC:3149-3242): it goes on from where the hand let it go, to the square under it that takes it or back home
// in a 0.2 s glide. Put back, it stays picked. A rival's piece floats back; a quick pinch on it opens its card.
void WarlokXrGame::drop_carried_piece() {
    const std::string pid = dragging_piece_id_;
    const bool look = piece_look_;
    const DuelHand& d = dh_[piece_hand_];
    if (auto pv = piece_vis_.find(pid); pv != piece_vis_.end()) {
        pv->second.pos = pv->second.start_pos = dragging_piece_pos_;
        pv->second.move_t = 0.0f;
        pv->second.move_dur = settings_.reduced_motion ? 0.01f : 0.2f;
    }
    dragging_piece_id_.clear();
    piece_look_ = false;
    battle_preview_text_.clear();
    duel_hud_dirty_ = true;
    const int sx = piece_snap_x_, sy = piece_snap_y_;
    piece_snap_x_ = piece_snap_y_ = -1;
    const auto* att = WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(pid));
    if (!att) return;
    const glm::vec3 hp = (piece_fist_ || d.ray) ? (piece_fist_ ? d.palm : d.pinch)
                                                : (d.pinch_s >= 0.9f ? d.pinch : piece_firm_pos_ + (d.palm - piece_firm_palm_));
    if (look) {
        // a quick pinch (under 0.3 s, the hand moved under 3 cm) leaves its card open to read, or closes one already open;
        // held longer, the card goes with the piece (PC:3158-3173). The time is the hand's: the filter's wait before it lets go
        // (0.08 s for a pinch) is left out, or a 0.15 s tap read as 0.32 s (the PICO hand-tracker model, 2026-12-05).
        const float held = std::max(0.0f, piece_held_t_ - (piece_fist_ ? d.grasp_lag : d.pinch_lag));
        const float moved = glm::length(hp - piece_pick_at_);
        const bool tap = held < 0.3f && moved < 0.03f;
        if (!tap || piece_look_was_open_) inspect_piece(nullptr, false);
        return;
    }
    if (inspecting(pid)) inspect_piece(nullptr, false);   // opened as you picked it up; it closes as you set it down (PC:3176)
    // A set card stays on its square: carried off and let go where it can't go, it says why instead of floating back without
    // a word (PC:3178-3196; playtests 10, 16, 18), in gold.
    if ((sx < 0 || sy < 0) && duel_.Current == 0 && att->Owner == 0 && WarlokCore::IsSetCard(*att) && glm::length(hp - piece_pick_at_) > 0.06f) {
        const std::string name = ui::fstr_to_utf8(WarlokCore::RoyalCardName(att->Card).ToUpper());
        const bool moves = legal_moves_for(*att).Num() > 0;
        const bool on_monster = att->Kind == WarlokCore::EPieceKind::Spell && att->bHasCard && att->Card.Rank == 11 &&
                                WarlokCore::MonstersOf(duel_, 0).Num() > 0;
        std::string t;
        if (att->Kind == WarlokCore::EPieceKind::Trap) t = moves ? name + " MOVES ONE SQUARE: SET IT DOWN ON A GREEN SQUARE" : name + " HAS MOVED THIS TURN";
        else if (on_monster) t = name + ": SET IT DOWN ON YOUR MONSTER" + (moves ? " OR A GREEN SQUARE" : "") + ", OR TURN YOUR HAND OVER TO CAST IT";
        else if (moves) t = name + " MOVES ONE SQUARE: SET IT DOWN ON A GREEN SQUARE, OR TURN YOUR HAND OVER TO CAST IT";
        else t = name + ": PICK IT UP AND TURN YOUR HAND OVER TO CAST IT";
        toast(t);
        WARLOK_LOG_INFO("INPUT set card %s let go off its squares: \"%s\"", pid.c_str(), t.c_str());
    }
    if (duel_.Current != 0) return;
    const float piece_held = std::max(0.0f, piece_held_t_ - (piece_fist_ ? d.grasp_lag : d.pinch_lag));
    const float piece_moved = glm::length(hp - piece_pick_at_);
    // Run v2 (CoachDefense: "FOR DEFENSE: SET IT DOWN, THEN PINCH IT TWICE"): a quick second pinch on your already-picked
    // face-up monster toggles ATK <-> DEF cleanly with one hand (alongside the free-hand pinch while carrying).
    if (!d.ray && !piece_fist_ && piece_was_picked_ && !rails_on() && piece_held < 0.35f && piece_moved < 0.04f &&
        (sx < 0 || (att->X == sx && att->Y == sy)) && att->Owner == 0 && att->Kind == WarlokCore::EPieceKind::Monster && !att->bFaceDown) {
        if (apply_player_action(WarlokCore::FAction::Toggle(att->Id)) && audio_) audio_->play_sfx("S_UITick", 0.5f, 0.8f);
        selected_piece_id_.clear();
        return;
    }
    if (sx < 0 || sy < 0) return;   // no square of its own under it: home, no move, and it stays picked (PC:3211-3221)
    const auto* occ = WarlokCore::PieceAt(duel_, sx, sy);
    if (att->X == sx && att->Y == sy) {
        // the mouse's ray back on its own square: the second time switches its stance or flips it
        if (piece_was_picked_ && d.ray) {
            if (att->bFaceDown) apply_player_action(WarlokCore::FAction::Flip(att->Id));
            else apply_player_action(WarlokCore::FAction::Toggle(att->Id));
            selected_piece_id_.clear();
        } else {
            selected_piece_id_ = pid;
        }
        return;
    }
    // A set J put on one of your monsters casts on it (WarlokPlayerController.cpp:659-664; playtest 16).
    if (att->Kind == WarlokCore::EPieceKind::Spell && att->bHasCard && att->Card.Rank == 11 && occ && occ->Owner == 0 &&
        occ->Kind == WarlokCore::EPieceKind::Monster) {
        apply_player_action(WarlokCore::FAction::Flip(att->Id, occ->Id));
        selected_piece_id_.clear();
        return;
    }
    // Leader self-crush 2-drop safety confirmation!
    if (att->Kind == WarlokCore::EPieceKind::Leader && occ && occ->Owner == 0 && occ->Id != att->Id) {
        if (leader_crush_bx_ != sx || leader_crush_by_ != sy) {
            leader_crush_bx_ = sx;
            leader_crush_by_ = sy;
            duel_banner_text_ = "CONFIRM LEADER CRUSH";
            duel_sub_text_ = "Move your Leader there again to sacrifice your unit.";
            duel_banner_timer_ = 2.4f;
            duel_hud_dirty_ = true;
            return;
        }
    }
    if (!apply_player_action(WarlokCore::FAction::MoveTo(ui::utf8_to_fstr(pid), sx, sy))) selected_piece_id_.clear();   // the pick is dropped
}

// --- The props a hand holds: the hourglass, the drawer, the turntable -----------------------------------------------------

void WarlokXrGame::update_prop_holds(const xr::XrFrameInput& input) {
    const float dt = input.dt;
    const bool holding_card = dragging_card_idx_ >= 0 || dragging_bundle_;

    // Lit while a fingertip is at them.
    const glm::vec3 waist = hourglass_world();
    auto in_hg = [&](const glm::vec3& p) {
        const glm::vec3 dd = p - waist;
        return glm::length(glm::vec2(dd.x, dd.z)) < 0.055f && std::fabs(dd.y) < 0.083f;
    };
    const glm::vec3 plaque = menu_plaque_world() - glm::vec3(0.0f, 0.0035f, 0.0f);
    hg_hover_ = menu_hover_ = false;
    for (const DuelHand& d : dh_) {
        if (!d.live) continue;
        if (in_hg(d.tip)) hg_hover_ = true;
        const glm::vec3 dd = d.tip - plaque;
        if (glm::length(glm::vec2(dd.x, dd.z)) < 0.07f && std::fabs(dd.y) < 0.045f) menu_hover_ = true;
    }

    // The hourglass in a hand (DC:502-657): it rolls with the hand; a quick pinch, or turning it 120 degrees, ends the turn.
    // A fist's let-go is never a tap (DCU:563-575).
    if (hg_hand_ >= 0) {
        DuelHand& d = dh_[hg_hand_];
        hg_hold_t_ += dt;
        const float yaw = glm::degrees(turntable_angle_);
        const glm::vec3 stand_x = tm_dir({ std::cos(glm::radians(yaw)), std::sin(glm::radians(yaw)), 0.0f });
        if (d.live && d.lost_t <= 0.0f) {
            const glm::vec3 up = d.palm_rot * glm::vec3(0.0f, 1.0f, 0.0f);
            const glm::vec3 fwd = glm::normalize(glm::cross(glm::vec3(0, 1, 0), stand_x));
            const float r = glm::degrees(std::atan2(glm::dot(up, fwd), up.y));
            hg_delta_ = std::clamp(hg_delta_ + wrap180(r - hg_ref_roll_), -220.0f, 400.0f);
            hg_ref_roll_ = r;
        }
        if (!d.live || !(hg_fist_ ? d.grasp_down : d.pinch_down)) {
            const bool tap = !hg_fist_ && hg_hold_t_ < 0.6f && std::fabs(hg_delta_) < 45.0f;
            const bool turned = std::fabs(hg_delta_) >= 120.0f;
            if (tap || turned) {
                if (duel_.Current == 0 && !holding_card) {
                    if (audio_) audio_->play_sfx("S_TurnChange", 0.7f, 1.2f);
                    apply_player_action(WarlokCore::FAction::EndTurn());
                } else {
                    hg_wobble_ = 14.0f;
                    if (audio_) audio_->play_sfx("S_UIBack", 0.5f, 0.8f);
                    toast(duel_.Current != 0 ? "NOT YOUR TURN" : "PLAY OR RETURN THE CARD FIRST");
                }
            }
            hg_hand_ = -1;
            hg_delta_ = 0.0f;
        }
    }

    // The drawer in a hand (CH:3546-3773): it slides with the hand along its own axis; let go, a tap opens or shuts it.
    if (drawer_hand_ >= 0) {
        DuelHand& d = dh_[drawer_hand_];
        if (d.lost_t <= 0.0f) drawer_hold_t_ += dt;   // don't count tracker drop-out time as a long hold on a quick tap
        const float a = glm::radians(-125.0f);
        const glm::vec3 u_world = tm_dir({ std::cos(a) * side_sign(), std::sin(a), 0.0f });
        const bool let_go = !d.live || !(drawer_grab_pinch_ ? d.pinch_down : d.grasp_down);
        if (!let_go) {
            // Held by the point that took it (CH:3651-3668: a pinch at the fingertip, a fist at the hand) for the whole hold: a
            // real palm is ~8 cm behind the fingertip, and switching between them read every tap as an 8 cm pull (playtest 27,
            // the play bot: the drawer never opened by hand).
            const glm::vec3 p = drawer_grab_pinch_ ? d.tip : d.palm;
            const float along = glm::dot(p - drawer_grab_pos_, u_world) / kTmReal;   // table metres along the drawer
            const float was = drawer_slide_;
            if (d.lost_t <= 0.0f) drawer_slide_ = std::clamp(drawer_grab_open_ + along / 0.36f, 0.0f, 1.0f);
            // its speed along its axis, table metres a second, smoothed as Unreal's (DrawerVel, CH:3703-3705)
            drawer_vel_ = dt > 0.0f ? glm::mix(drawer_vel_, (drawer_slide_ - was) * 0.36f / dt, 0.35f) : 0.0f;
            // Pushed shut on staged cards, it latches: the fusion goes off and the hand lets go (CH:3722-3745, playtest 18: the
            // hand coming away after the push drew it 15 cm open again). Shut is at 3 mm, and it counts as open again only past
            // 15 mm (DrawerShutM / DrawerUnshutM, CH:210, 3728): a pinch on a shut drawer's pull moves it a few millimetres
            // and back, and that isn't a push shut.
            (void)was;
            const bool shut_now = drawer_shut_ ? drawer_slide_ * 0.36f < 0.015f : drawer_slide_ * 0.36f <= 0.003f;
            const bool latch = shut_now && !drawer_shut_ && !drawer_card_ids_.empty() && !fusion_stack_ready_;
            drawer_shut_ = shut_now;
            if (latch) {
                drawer_slide_ = 0.0f;
                drawer_open_ = false;
                drawer_vel_ = 0.0f;
                WARLOK_LOG_INFO("INPUT drawer pushed shut on %zu staged card%s by hand %d: it latches shut", drawer_card_ids_.size(),
                                drawer_card_ids_.size() == 1 ? "" : "s", drawer_hand_);
                drawer_hand_ = -1;
                duel_hud_dirty_ = true;
            }
        } else {
            // Let go (LetGoDrawer, CH:3676-3687): taken and let go within 0.45 s, the drawer moved under 3 cm: a tap opens a shut
            // drawer and shuts an open one; else it slides on the way it was going (a push shuts it, a pull opens it: faster than
            // 0.3 table m/s), else to the nearer end. The release frame's hand doesn't move it.
            const float held = std::max(0.0f, drawer_hold_t_ - (drawer_grab_pinch_ ? d.pinch_lag : d.grasp_lag));
            const bool tap = held < 0.45f && std::fabs(drawer_slide_ - drawer_grab_open_) * 0.36f < 0.03f;
            drawer_open_ = tap ? drawer_grab_open_ < 0.5f : drawer_vel_ > 0.3f ? true : drawer_vel_ < -0.3f ? false : drawer_slide_ > 0.5f;
            WARLOK_LOG_INFO("INPUT drawer let go by hand %d after %.2f s, moved %.1f cm at %.2f m/s (%s): it %s", drawer_hand_, held,
                            (drawer_slide_ - drawer_grab_open_) * 36.0f, drawer_vel_,
                            tap ? "a tap" : std::fabs(drawer_vel_) > 0.3f ? "it carries on" : "the nearer end", drawer_open_ ? "opens" : "shuts");
            drawer_hand_ = -1;
            duel_hud_dirty_ = true;
        }
    }

    // The turntable in a hand: duel_wheel.cpp (tick_turntable), every frame with the rest of the wheel.
}

// The open drawer fills itself (CH:3322-3398 UpdateHoverFill): the pick hand, empty, over its beds for 0.35 s stages your
// strongest fusion (BestFusionPicks; with cards already in it, the rest of the best hand holding them). Once a visit: the
// hand leaves the beds before it fills them again. Not a hand at the pull, on its way to shut it.
void WarlokXrGame::update_hover_fill(float dt) {
    const int ph = pick_hand();
    const DuelHand& pick = dh_[ph];
    const bool holding = dragging_card_idx_ >= 0 || dragging_bundle_ || !dragging_piece_id_.empty() || hg_hand_ == ph || wheel_hand_ == ph;
    const bool rails_ok = !rails_on() || rail_step().Lesson == WarlokCore::ERailLesson::Fusion;   // CH:3332
    const bool can = drawer_slide_ >= 0.9f && !holding && drawer_hand_ < 0 && duel_.Current == 0 && !duel_.Players[0].bCardPlayed &&
                     drawer_card_ids_.size() < 5 && rails_ok && pick.live && pick.lost_t <= 0.0f && !pick.ray;
    bool over = false;
    if (can) {
        const float tcm = 14.0f / 2030.0f;
        for (int k = 0; k < 5 && !over; ++k) over = glm::length(bed_card_quad(k).center - pick.tip) < 14.0f * tcm;
        if (over && glm::length(pick.tip - drawer_pull_world()) < 7.0f * 1.5f * tcm) over = false;
    }
    if (!over) {
        fill_dwell_ = 0.0f;
        if (can) fill_armed_ = true;
        return;
    }
    if ((fill_dwell_ += dt) < 0.35f || !fill_armed_) return;
    fill_armed_ = false;
    const auto& hand = duel_.Players[0].Hand;
    TArray<int32> picked;
    for (const auto& id : drawer_card_ids_) {
        for (int32 i = 0; i < hand.Num(); ++i) if (ui::fstr_to_utf8(hand[i].Id) == id) picked.Add(i);
    }
    int added = 0;
    for (const int32 i : WarlokCore::BestFusionPicks(hand, picked)) {
        const std::string cid = ui::fstr_to_utf8(hand[i].Id);
        if (drawer_card_ids_.size() >= 5 || std::find(drawer_card_ids_.begin(), drawer_card_ids_.end(), cid) != drawer_card_ids_.end()) continue;
        card_return_from(i, hand_card_quad(i, hand.Num(), 0.0f, false), false);   // it slides from the fan to its bed
        drawer_card_ids_.push_back(cid);
        ++added;
    }
    if (added > 0) {
        if (audio_) audio_->play_sfx("S_CardPlace", 0.5f, 1.15f);
        if (xr_session_) xr_session_->trigger_haptic(ph, 0.5f, 50.0f);
    } else if (drawer_card_ids_.empty()) {
        toast("NO FUSION IN YOUR HAND");
        if (audio_) audio_->play_sfx("S_UIBack", 0.4f);
    }
}

// The fan answers the pick hand (CH:1495-1561 UpdateHover): the card the fingertip is on, or the one nearest it within 10
// cm, which leans out to meet it; a pinch within 5 cm takes it. A controller picks by its ray. Nothing while a card is held.
void WarlokXrGame::update_fan_hover(const xr::XrFrameInput& input) {
    const auto& p0_hand = duel_.Players[0].Hand;
    const int ph = pick_hand();
    const DuelHand& d = dh_[ph];
    fan_pick_idx_ = -1;
    fan_pick_touch_ = false;
    fan_pick_d_ = 99.0f;
    const bool busy = dragging_card_idx_ >= 0 || dragging_bundle_ || (!dragging_piece_id_.empty() && piece_hand_ == ph) || drawer_hand_ == ph ||
                      hg_hand_ == ph || wheel_hand_ == ph;
    if (d.live && !busy) {
        const glm::vec3 tip = d.tip;
        float best_card_t = 99.0f;
        // Touching: the fingertip within 3.5 cm of a card's face, inside its outline. The fan's cards overlap a millimetre
        // apart, so of the cards touched, the one seen on top there, from the eye through the fingertip, is the one meant
        // (playtest 27, the play bot: the nearest plane, with the lean's 1 cm pull, took the card under the one touched).
        int touch_idx = -1;
        float touch_t = 99.0f;
        const Ray eye_ray{ input.head.pos, glm::normalize(tip - input.head.pos + glm::vec3(0.0f, 0.0f, 1e-5f)) };
        for (int i = 0; i < p0_hand.Num(); ++i) {
            if (staged_slot(p0_hand[i].Id) >= 0) continue;   // in the drawer, not in the fan (CH:1526); it is taken from its bed
            // Its place in the fan, without the hover's lean (HitCard tests V.Rest, CH:1447): a card leaning out toward the hand
            // must not come in front of the card the fingertip is on and take the pinch (the PICO tracker model: 8 of 9 wrong picks).
            const WorldQuad cq = fan_rest_quad(i, p0_hand.Num());
            const glm::vec3 l = tip - cq.center;
            if (std::fabs(glm::dot(l, cq.right)) > cq.width * 0.5f + 0.01f || std::fabs(glm::dot(l, cq.up)) > cq.height * 0.5f + 0.01f ||
                std::fabs(glm::dot(l, cq.normal)) > 0.035f) continue;
            float t = 0, u = 0, v = 0;
            WorldQuad pad = cq;
            pad.width += 0.02f;
            pad.height += 0.02f;
            const float tt = ray_intersect_quad(eye_ray, cq, 2.5f, t, u, v) ? t
                           : ray_intersect_quad(eye_ray, pad, 2.5f, t, u, v) ? (10.0f + t)
                                                                             : (50.0f + std::fabs(glm::dot(l, cq.normal)));
            if (tt < touch_t) { touch_t = tt; touch_idx = i; }
        }
        // Not the fingertip: the palm on a card (the fan keeps the palm, CH:1511-1512), so a fist takes the card it closes on.
        // Same eye-ray front-most rule as the fingertip so a fist on an uncovered strip never takes the card hidden 1 mm behind it.
        if (touch_idx < 0 && !d.ray) {
            float palm_t = 99.0f;
            const Ray palm_ray{ input.head.pos, glm::normalize(d.palm - input.head.pos + glm::vec3(0.0f, 0.0f, 1e-5f)) };
            for (int i = 0; i < p0_hand.Num(); ++i) {
                if (staged_slot(p0_hand[i].Id) >= 0) continue;
                const WorldQuad cq = fan_rest_quad(i, p0_hand.Num());
                const glm::vec3 l = d.palm - cq.center;
                if (std::fabs(glm::dot(l, cq.right)) > cq.width * 0.5f + 0.006f || std::fabs(glm::dot(l, cq.up)) > cq.height * 0.5f + 0.006f ||
                    std::fabs(glm::dot(l, cq.normal)) >= 0.035f) continue;
                float t = 0, u = 0, v = 0;
                WorldQuad pad = cq;
                pad.width += 0.012f;
                pad.height += 0.012f;
                const float tt = ray_intersect_quad(palm_ray, cq, 2.5f, t, u, v) ? t
                               : ray_intersect_quad(palm_ray, pad, 2.5f, t, u, v) ? (10.0f + t)
                                                                                  : (50.0f + std::fabs(glm::dot(l, cq.normal)));
                if (tt < palm_t) { palm_t = tt; touch_idx = i; }
            }
        }
        for (int i = 0; i < p0_hand.Num(); ++i) {
            const WorldQuad cq = d.ray ? hand_card_quad(i, p0_hand.Num(), 0.0f, i == selected_hand_idx_) : fan_rest_quad(i, p0_hand.Num());
            if (touch_idx >= 0) { hovered_hand_idx_ = touch_idx; fan_pick_d_ = 0.0f; fan_pick_touch_ = true; break; }   // a fingertip or a controller's tip on it
            if (staged_slot(p0_hand[i].Id) >= 0) continue;
            if (!d.ray) {
                // Not touching: the card nearest the fingertip within 10 cm leans out to it (the one leaning keeps it unless
                // another is 1 cm nearer), and a pinch within 5 cm takes it (CH:1518-1534).
                const glm::vec3 l = tip - cq.center;
                const float dx = std::max(std::fabs(glm::dot(l, cq.right)) - cq.width * 0.5f, 0.0f);
                const float dy = std::max(std::fabs(glm::dot(l, cq.up)) - cq.height * 0.5f, 0.0f);
                const float dn = glm::dot(l, cq.normal);
                const float dd = std::sqrt(dx * dx + dy * dy + dn * dn) - (i == fan_approach_idx_ ? 0.01f : 0.0f);
                if (dd < 0.10f && dd < fan_pick_d_) { fan_pick_d_ = dd; hovered_hand_idx_ = i; }
                continue;
            }
            float t = 0, u = 0, v = 0;
            if (ray_intersect_quad(Ray{ d.aim_o, d.aim_d }, cq, 2.5f, t, u, v) && t < best_card_t) {
                best_card_t = t;
                hovered_hand_idx_ = i;
                fan_pick_d_ = 0.0f;
            }
        }
        fan_approach_idx_ = !d.ray ? hovered_hand_idx_ : -1;
        // the card a pinch would take now: touched, on the ray, or within 5 cm
        if (hovered_hand_idx_ >= 0 && (d.ray || fan_pick_d_ <= 0.05f)) fan_pick_idx_ = hovered_hand_idx_;
    } else {
        fan_approach_idx_ = -1;
    }
    if (capture_hover_card_ >= 0 && capture_hover_card_ < p0_hand.Num()) hovered_hand_idx_ = capture_hover_card_;
    // The hover's tick (CH:1552-1556): a card newly under the fingertip (touched, not only leaning out) ticks, and the pick
    // hand feels it.
    const std::string touched = fan_pick_touch_ && hovered_hand_idx_ >= 0 && hovered_hand_idx_ < p0_hand.Num() ? ui::fstr_to_utf8(p0_hand[hovered_hand_idx_].Id) : std::string();
    if (touched != fan_hover_id_ && !touched.empty()) {
        ++fan_hover_ticks_;
        if (audio_) audio_->play_sfx("S_UITick", 0.3f, 1.3f);
        if (xr_session_) xr_session_->trigger_haptic(ph, 0.25f, 20.0f);
    }
    fan_hover_id_ = touched;
}

// TryTakeDrawer (CH:3646-3674): a pinch with the fingertip within 7 cm of the pull, or a fist with the palm within 10 cm; or,
// drawn out past 8 cm, of the side handle on the wall that faces you (playtest 18).
bool WarlokXrGame::try_take_drawer(int h, bool fist) {
    if (drawer_hand_ >= 0) return false;
    const DuelHand& d = dh_[h];
    const glm::vec3 p = fist ? d.palm : d.tip;
    const float reach = fist ? 0.10f : 0.07f;
    const float d_pull = glm::length(p - drawer_pull_world());
    const float d_side = drawer_slide_ * 0.36f > 0.08f ? glm::length(p - drawer_side_world()) : 1e9f;
    if (std::min(d_pull, d_side) > reach) return false;
    drawer_hand_ = h;
    drawer_hold_t_ = 0.0f;
    drawer_grab_pos_ = p;
    drawer_grab_open_ = drawer_slide_;
    drawer_grab_pinch_ = !fist;
    drawer_vel_ = 0.0f;
    drawer_took_side_ = d_side < d_pull;
    if (audio_) audio_->play_sfx("S_UITick", 0.4f, 0.8f);
    if (xr_session_) xr_session_->trigger_haptic(h, 0.4f, 40.0f);
    WARLOK_LOG_INFO("INPUT drawer taken by hand %d (%s) at the %s, %.0f cm open", h, fist ? "a fist" : "a pinch", d_side < d_pull ? "side handle" : "pull",
                    drawer_slide_ * 36.0f);
    return true;
}

// DrawerSidePoint (CH:3616-3623): on the drawer's wall that faces you, 7.5 cm behind its front, 14.2 cm to the side, 3 cm up.
glm::vec3 WarlokXrGame::drawer_side_world() const {
    const float a = glm::radians(-125.0f);
    const glm::vec2 u(std::cos(a), std::sin(a)), side(-u.y, u.x);
    const float r = 0.55f + 0.36f * drawer_slide_ - 0.075f;
    const glm::vec2 at = u * r + side * 0.142f;
    return tm_world({ at.x * side_sign(), at.y, 0.638f + 0.030f });   // mirrored with the drawer for LEFT-HANDED
}

// A pinch or a fist at the hourglass's waist takes it (DCU:553-561, 620-638).
bool WarlokXrGame::try_take_hourglass(int h, bool fist) {
    if (hg_hand_ >= 0) return false;
    const DuelHand& d = dh_[h];
    const glm::vec3 waist = hourglass_world();
    auto in_hg = [&](const glm::vec3& p) {
        const glm::vec3 dd = p - waist;
        return glm::length(glm::vec2(dd.x, dd.z)) < 0.055f && std::fabs(dd.y) < 0.083f;
    };
    if (!in_hg(d.tip) && !in_hg(d.palm)) return false;
    const float yaw = glm::degrees(turntable_angle_);
    const glm::vec3 stand_x = tm_dir({ std::cos(glm::radians(yaw)), std::sin(glm::radians(yaw)), 0.0f });
    const glm::vec3 up = d.palm_rot * glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 fwd = glm::normalize(glm::cross(glm::vec3(0, 1, 0), stand_x));
    hg_hand_ = h;
    hg_fist_ = fist;
    hg_hold_t_ = 0.0f;
    hg_ref_roll_ = glm::degrees(std::atan2(glm::dot(up, fwd), up.y));
    hg_delta_ = 0.0f;
    turntable_vel_ = 0.0f;   // taking it stops a coasting turntable (DC:579)
    if (xr_session_) xr_session_->trigger_haptic(h, 0.6f, 40.0f);
    return true;
}

// try_take_wheel: duel_wheel.cpp (a pinch anywhere on the turntable off the squares; DCU:719-747).

// PickPressed's cards (CH:1593-1643), the pick hand's pinch or fist, on any turn: a fist at the drawer's cards takes them all
// ("pinch one, fist all", CH:1600-1615); a pinch or fist on the fused stack over the shut drawer takes it all; a pinch on a
// staged card in its bed takes just that one out; else the fan card the fingertip (or the palm) is on, or the one leaning out
// within 5 cm of the fingertip. On rails a fan card the step doesn't want is refused here.
bool WarlokXrGame::try_pick_card(int h, bool fist, const xr::XrFrameInput& input) {
    const DuelHand& d = dh_[h];
    const auto& p0_hand = duel_.Players[0].Hand;
    const glm::vec3 tip = d.tip;
    auto hand_index = [&](const std::string& id) {
        for (int32 i = 0; i < p0_hand.Num(); ++i) if (ui::fstr_to_utf8(p0_hand[i].Id) == id) return static_cast<int>(i);
        return -1;
    };
    // The whole of the drawer's cards in the hand (BeginHold(TrayIds, bundle)): one card of them starts by its kind, as a card
    // picked from the fan (CH:1771-1784; a lone J / Q / A face-up, a K set), two or more as a fusion does.
    auto take_bundle = [&](const char* how) {
        const int n = static_cast<int>(drawer_card_ids_.size());
        std::vector<WorldQuad> from;
        for (int k = 0; k < n; ++k) from.push_back(fusion_stack_ready_ ? fusion_stack_quad(k, n) : bed_card_quad(std::min(k, 4)));
        bool trap = false, spell = false;
        if (n == 1) {
            const int i = hand_index(drawer_card_ids_[0]);
            if (i >= 0) { trap = WarlokCore::IsTrapCard(p0_hand[i]); spell = WarlokCore::IsSpellCard(p0_hand[i]); }
        }
        dragging_bundle_ = true;
        place_face_down_ = WarlokCore::PlayStartsFaceDown(duel_, rails_on(), trap, spell, n > 1);
        begin_card_hold(h, fist, from);
        if (audio_) audio_->play_sfx("S_UIConfirm", 0.45f, 1.1f);
        WARLOK_LOG_INFO("INPUT the drawer's %d card%s taken by hand %d (%s)%s", n, n == 1 ? "" : "s", h, how,
                        n == 1 ? (spell ? ": a lone spell, face-up" : trap ? ": a lone trap, set" : "") : "");
        return true;
    };
    // A fist at the rack, or within 12 cm of one of its cards, takes them all to play (CH:1600-1615).
    if (fist && !drawer_card_ids_.empty() && (fusion_stack_ready_ || drawer_slide_ >= 0.9f)) {
        const int n = static_cast<int>(drawer_card_ids_.size());
        for (int k = 0; k < n; ++k) {
            const WorldQuad q = fusion_stack_ready_ ? fusion_stack_quad(k, n) : bed_card_quad(std::min(k, 4));
            if (glm::length(d.palm - q.center) < 0.12f || glm::length(tip - q.center) < 0.07f) return take_bundle("a fist: all of them");
        }
    }
    if (fusion_stack_ready_) {
        const int n = static_cast<int>(drawer_card_ids_.size());
        for (int k = 0; k < n; ++k) {
            if (glm::length(tip - fusion_stack_quad(k, n).center) >= 0.07f) continue;
            return take_bundle("the fused stack");
        }
    }
    // A staged card comes back out with a pinch (CH:1633-1640: "a pinch on a staged card takes just that one out"). It is in
    // your hand again: let go over a bed it is laid back in, over a square that takes it it is played, anywhere else it glides
    // back to the fan. On the rails and off them, so nothing laid in the drawer is ever stuck there. Touching as the fan's
    // cards are (CH:1438-1455): the fingertip within 3.5 cm of the card's face, inside its outline.
    if (!fist && drawer_slide_ >= 0.9f && !fusion_stack_ready_ && !drawer_card_ids_.empty()) {
        const int n = std::min(static_cast<int>(drawer_card_ids_.size()), 5);
        int best = -1;
        float best_d = 1e9f;
        for (int s = 0; s < n; ++s) {
            const WorldQuad q = bed_card_quad(s);
            const glm::vec3 l = tip - q.center;
            if (std::fabs(glm::dot(l, q.right)) > q.width * 0.5f + 0.006f || std::fabs(glm::dot(l, q.up)) > q.height * 0.5f + 0.006f ||
                std::fabs(glm::dot(l, q.normal)) > 0.035f) continue;
            const float dd = glm::length(l);
            if (dd < best_d) { best_d = dd; best = s; }
        }
        const int idx = best >= 0 ? hand_index(drawer_card_ids_[static_cast<size_t>(best)]) : -1;
        if (idx >= 0) {
            const WorldQuad was = bed_card_quad(best);
            // the cards behind it each move up a bed, sliding there
            for (int s = best + 1; s < n; ++s) card_return_from(hand_index(drawer_card_ids_[static_cast<size_t>(s)]), bed_card_quad(s), false);
            WARLOK_LOG_INFO("DRAWER unstage %s (bed %d of %d)", drawer_card_ids_[static_cast<size_t>(best)].c_str(), best + 1, n);
            drawer_card_ids_.erase(drawer_card_ids_.begin() + best);
            const auto& card = p0_hand[idx];
            place_face_down_ = WarlokCore::PlayStartsFaceDown(duel_, rails_on(), WarlokCore::IsTrapCard(card), WarlokCore::IsSpellCard(card), false);
            dragging_card_idx_ = idx;
            begin_card_hold(h, fist, { was });
            if (audio_) audio_->play_sfx("S_UIConfirm", 0.45f, 1.1f);
            if (xr_session_) xr_session_->trigger_haptic(h, 0.6f, 50.0f);
            return true;
        }
    }
    int pick_idx = fan_pick_idx_;
    bool pick_touch = fan_pick_touch_;
    float pick_d = fan_pick_d_;
    // A fist closes the fingers behind the card while the palm holds it: check the card under the palm first so a
    // curled fingertip 3 cm behind a neighbour doesn't steal the pick from the card the palm closed on.
    if (fist && !d.ray) {
        int palm_idx = -1;
        float palm_t = 99.0f;
        const Ray palm_ray{ input.head.pos, glm::normalize(d.palm - input.head.pos + glm::vec3(0.0f, 0.0f, 1e-5f)) };
        for (int i = 0; i < p0_hand.Num(); ++i) {
            if (staged_slot(p0_hand[i].Id) >= 0) continue;
            const WorldQuad cq = fan_rest_quad(i, p0_hand.Num());
            const glm::vec3 l = d.palm - cq.center;
            if (std::fabs(glm::dot(l, cq.right)) > cq.width * 0.5f + 0.006f || std::fabs(glm::dot(l, cq.up)) > cq.height * 0.5f + 0.006f ||
                std::fabs(glm::dot(l, cq.normal)) >= 0.035f) continue;
            float t = 0, u = 0, v = 0;
            WorldQuad pad = cq;
            pad.width += 0.012f;
            pad.height += 0.012f;
            const float tt = ray_intersect_quad(palm_ray, cq, 2.5f, t, u, v) ? t
                           : ray_intersect_quad(palm_ray, pad, 2.5f, t, u, v) ? (10.0f + t)
                                                                              : (50.0f + std::fabs(glm::dot(l, cq.normal)));
            if (tt < palm_t) { palm_t = tt; palm_idx = i; }
        }
        if (palm_idx >= 0) { pick_idx = palm_idx; pick_touch = true; pick_d = 0.0f; }
    }
    if (pick_idx < 0 || pick_idx >= p0_hand.Num()) return false;
    // Which card and why, with the cards beside it: a wrong neighbour picked in the fan shows here. The fingertip and the palm
    // from each card's place in the fan (fan_rest_quad, the touch test's), cm right/up/out.
    auto fan_line = [&]() {
        std::string fan;
        for (int i = 0; i < p0_hand.Num(); ++i) {
            const WorldQuad cq = fan_rest_quad(i, p0_hand.Num());
            const glm::vec3 l = tip - cq.center, lp = d.palm - cq.center;
            char b[128];
            std::snprintf(b, sizeof(b), "%s%d:%s(%.1f,%.1f,%.1f|palm %.1f,%.1f,%.1f)", i ? " " : "", i, ui::fstr_to_utf8(p0_hand[i].Id).c_str(),
                          glm::dot(l, cq.right) * 100.0f, glm::dot(l, cq.up) * 100.0f, glm::dot(l, cq.normal) * 100.0f,
                          glm::dot(lp, cq.right) * 100.0f, glm::dot(lp, cq.up) * 100.0f, glm::dot(lp, cq.normal) * 100.0f);
            fan += b;
        }
        return fan;
    };
    // On rails a card the step doesn't want is refused here, at the pick (CH:1620, 1641 RefuseRailPick): it never leaves the
    // fan, and the toast says what the lesson wants.
    if (refuse_rail_pick(pick_idx, h)) {
        WARLOK_LOG_INFO("INPUT fan pick refused: card %d by hand %d (%s, %s, %.1f cm); from each card: %s", pick_idx, h, fist ? "a fist" : "a pinch",
                        pick_touch ? "touched" : "nearest", pick_d * 100.0f, fan_line().c_str());
        return true;
    }
    const auto& card = p0_hand[pick_idx];
    // It starts as the rules say (PlayStartsFaceDown: a trap set, J/Q/A face-up, a monster face-down unless the lesson wants
    // it up), in ATK.
    place_face_down_ = WarlokCore::PlayStartsFaceDown(duel_, rails_on(), WarlokCore::IsTrapCard(card), WarlokCore::IsSpellCard(card), false);
    const float lift = pick_idx < static_cast<int>(hand_vis_.size()) ? hand_vis_[static_cast<size_t>(pick_idx)].hover * 0.016f : 0.0f;
    const WorldQuad was = hand_card_quad(pick_idx, p0_hand.Num(), lift, false);
    dragging_card_idx_ = pick_idx;
    begin_card_hold(h, fist, { was });
    WARLOK_LOG_INFO("INPUT fan pick: card %d %s by hand %d (%s, %s, %.1f cm)%s; fingertip from each card's place, cm right/up/out: %s",
                    pick_idx, ui::fstr_to_utf8(card.Id).c_str(), h, fist ? "a fist" : "a pinch", pick_touch ? "touched" : "nearest",
                    pick_d * 100.0f, duel_.Current != 0 ? ", on the rival's turn: it waits for yours" : "", fan_line().c_str());
    if (audio_) audio_->play_sfx("S_UIConfirm", 0.45f, 1.1f);   // BeginHold (CH:1787)
    return true;
}

// BeginHold (CH:1745-1790): the card (or the drawer's cards) in the hand that took it, by the gesture that took it; the card
// read in the air is put away; each held card settles from where it was into the hand.
void WarlokXrGame::begin_card_hold(int h, bool fist, const std::vector<WorldQuad>& from) {
    const DuelHand& d = dh_[h];
    card_hand_ = h;
    card_fist_ = fist;
    place_def_ = false;
    palm_away_t_ = 99.0f;
    dragging_card_pos_ = fist ? d.palm : d.pinch;
    card_firm_pos_ = dragging_card_pos_;
    card_firm_palm_ = d.palm;
    selected_piece_id_.clear();
    pending_spell_id_.clear();
    inspect_piece(nullptr, false);   // "picking up a card puts the inspected card away" (CH:1747)
    held_from_ = from;
    held_attach_ = settings_.reduced_motion ? 1.0f : 0.0f;
    held_settle_t0_ = elapsed_sec_;
    held_def_t0_ = -1.0f;
    held_flip_t_ = 1.0f;             // FlipT = 1: no turn-over as it comes up (CH:1784)
    held_def_a_ = 0.0f;
    held_shown_down_ = place_face_down_;
    card_back_zone_ = false;
    card_snap_x_ = card_snap_y_ = -1;
    if (xr_session_) xr_session_->trigger_haptic(h, 0.6f, 50.0f);   // Pulse(Hand, 0.6, 0.05)
    duel_hud_dirty_ = true;
}

// The held card's own clock (UpdateFlip's FlipT, Layout's Attach; CH:1710-1733, 1360-1371): a change of side starts the
// turn-over, DEF eases it sideways, and the settle into the hand runs out.
void WarlokXrGame::tick_held_card(float dt) {
    const bool rm = settings_.reduced_motion;
    const bool settling = held_attach_ < 1.0f;
    held_attach_ = rm ? 1.0f : std::min(1.0f, held_attach_ + dt / 0.10f);
    if (settling && held_attach_ >= 1.0f && held_settle_t0_ >= 0.0f) {
        held_settle_took_ = elapsed_sec_ - held_settle_t0_;
        held_settle_t0_ = -1.0f;
    }
    if (place_face_down_ != held_shown_down_) {
        held_shown_down_ = place_face_down_;
        held_flip_t_ = rm ? 1.0f : 0.0f;
        if (!rm) WARLOK_LOG_INFO("WARLOK_XRHAND the held card turns over: now %s", place_face_down_ ? "face-down" : "face-up");
    } else {
        const bool turning = held_flip_t_ < 0.18f;
        held_flip_t_ = std::min(1.0f, held_flip_t_ + dt);
        if (turning && held_flip_t_ >= 0.18f) held_flip_took_ = held_flip_t_;
    }
    const float def_goal = place_def_ ? 1.0f : 0.0f;
    if (held_def_a_ != def_goal && held_def_t0_ < 0.0f) held_def_t0_ = elapsed_sec_;
    held_def_a_ = rm ? def_goal : (def_goal > held_def_a_ ? std::min(def_goal, held_def_a_ + dt / 0.15f) : std::max(def_goal, held_def_a_ - dt / 0.15f));
    if (held_def_a_ == def_goal && held_def_t0_ >= 0.0f) {
        held_def_took_ = elapsed_sec_ - held_def_t0_ + dt;
        held_def_t0_ = -1.0f;
    }
}

// A or X (OnEndTurn, PC:2517-2522; HandleEndTurn, WarlokPlayerController.cpp:1618-1627): not with a card in the hand; a
// battle playing is skipped; else, on your turn, the turn ends as the hourglass ends it.
bool WarlokXrGame::duel_end_turn_button() {
    if (dragging_card_idx_ >= 0 || dragging_bundle_) {
        WARLOK_LOG_INFO("INPUT A/X with a card in the hand: no end of turn");
        return false;
    }
    if (battle_.active && battle_.fight) {
        WARLOK_LOG_INFO("INPUT A/X: the battle is skipped");
        end_battle();
        ++duel_buttons_ended_;
        return true;
    }
    if (duel_.Current != 0 || duel_.IsOver() || battle_.active || !dragging_piece_id_.empty()) return false;
    selected_piece_id_.clear();   // RequestEndTurn: Deselect (WarlokPlayerController.cpp:1834)
    if (audio_) audio_->play_sfx("S_TurnChange", 0.7f, 1.2f);
    const bool ok = apply_player_action(WarlokCore::FAction::EndTurn());
    if (ok) ++duel_buttons_ended_;
    WARLOK_LOG_INFO("INPUT A/X: %s", ok ? "the turn ends" : "refused");
    return ok;
}

// B or Y (OnTogglePosition, PC:2524-2529): holding a card, all three ways it can land (ToggleStance(true), CH:1667-1681:
// face-down ATK -> face-down DEF -> face-up ATK -> face-down ATK; a J / Q / A set or cast; a K stays set). Else the picked
// piece (HandleTogglePosition, WarlokPlayerController.cpp:1629-1745): a face-down one flips (a set spell casts, a set J asks
// for its monster when you have more than one), a face-up one switches ATK and DEF.
bool WarlokXrGame::duel_switch_button(int by_hand) {
    const auto& hand = duel_.Players[0].Hand;
    if (dragging_card_idx_ >= 0 || dragging_bundle_) {
        const WarlokCore::FCard* one = dragging_card_idx_ >= 0 && dragging_card_idx_ < hand.Num() ? &hand[dragging_card_idx_] : nullptr;
        if (dragging_bundle_ && drawer_card_ids_.size() == 1) {
            for (const auto& c : hand) if (ui::fstr_to_utf8(c.Id) == drawer_card_ids_[0]) one = &c;
        }
        if (!WarlokCore::GAllowFaceDown) {
            place_face_down_ = one && WarlokCore::IsTrapCard(*one);
            place_def_ = false;
            if (audio_) audio_->play_sfx("S_UIBack", 0.4f);
            if (xr_session_) xr_session_->trigger_haptic(card_hand_, 0.25f, 25.0f);
            return false;
        }
        if (one && WarlokCore::IsTrapCard(*one)) { place_face_down_ = true; place_def_ = false; }
        else if (one && WarlokCore::IsSpellCard(*one)) place_face_down_ = !place_face_down_;
        else if (place_face_down_ && !place_def_) place_def_ = true;
        else if (place_face_down_) { place_face_down_ = false; place_def_ = false; }
        else { place_face_down_ = true; place_def_ = false; }
        if (audio_) audio_->play_sfx("S_UITick", 0.45f, place_face_down_ ? (place_def_ ? 0.8f : 0.95f) : 1.2f);
        if (xr_session_) xr_session_->trigger_haptic(card_hand_, 0.35f, 30.0f);
        ++duel_buttons_switched_;
        WARLOK_LOG_INFO("INPUT B/Y by hand %d: the held card lands %s", by_hand,
                        place_face_down_ ? (place_def_ ? "face-down DEF" : "face-down ATK") : "face-up ATK");
        return true;
    }
    if (duel_.Current != 0 || duel_.IsOver() || battle_.active) return false;
    const auto* p = selected_piece_id_.empty() ? nullptr : WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(selected_piece_id_));
    if (!p || p->Owner != 0) return false;
    const FString id = p->Id;
    bool ok = false;
    if (p->Kind == WarlokCore::EPieceKind::Spell) {
        const auto mons = p->bHasCard && p->Card.Rank == 11 ? WarlokCore::MonstersOf(duel_, 0) : TArray<const WarlokCore::FPiece*>{};
        if (mons.Num() > 1) {
            pending_spell_id_ = selected_piece_id_;
            toast(ui::fstr_to_utf8(WarlokCore::RoyalCardName(p->Card).ToUpper()) + ": PINCH YOUR MONSTER");
            ok = true;
        } else {
            ok = apply_player_action(WarlokCore::FAction::Flip(id, mons.Num() == 1 ? mons[0]->Id : FString()));
            selected_piece_id_.clear();
        }
    } else if (p->bFaceDown) {
        ok = apply_player_action(WarlokCore::FAction::Flip(id));
    } else {
        ok = apply_player_action(WarlokCore::FAction::Toggle(id));
    }
    if (ok) {
        ++duel_buttons_switched_;
        if (audio_) audio_->play_sfx("S_UITick", 0.5f, 0.8f);
    }
    WARLOK_LOG_INFO("INPUT B/Y by hand %d on %s: %s", by_hand, ui::fstr_to_utf8(id).c_str(), ok ? "switched" : "refused");
    return ok;
}

// --- A hand's new pinch or fist, in Unreal's order (SelectPressed PC:2296-2510, GrabPressed PC:2563-2632) -----------------

void WarlokXrGame::duel_hand_pressed(int h, bool fist, const xr::XrFrameInput& input) {
    const DuelHand& d = dh_[h];
    const bool holding_card = dragging_card_idx_ >= 0 || dragging_bundle_;
    const bool my_turn = duel_.Current == 0;
    if (bot_.active) {
        const glm::vec3 hp = glm::vec3(glm::inverse(board_to_world()) * glm::vec4(fist ? d.palm : d.pinch, 1.0f));
        WARLOK_LOG_INFO("INPUT hand %d %s at board (%.0f, %.0f, %.0f) uu, %.2f tiles up; holding card %d stack %d piece '%s'", h, fist ? "fist" : "pinch",
                        hp.x, hp.y, hp.z, (hp.z - kTileTop) / kTile, dragging_card_idx_, dragging_bundle_ ? 1 : 0, dragging_piece_id_.c_str());
    }

    // The free hand's pinch while the other holds a card: the card's stance (PC:2320-2324).
    if (!fist && holding_card && card_hand_ != h) {
        toggle_held_stance(h);
        return;
    }
    // ... while the other carries your piece: it turns sideways for defence, or back, which uses its move (PC:2325-2337).
    if (!fist && !dragging_piece_id_.empty() && piece_hand_ != h && !piece_look_) {
        if (my_turn) {
            if (const auto* p = WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(dragging_piece_id_))) {
                const FString id = p->Id;
                if (apply_player_action(WarlokCore::FAction::Toggle(id)) && audio_) audio_->play_sfx("S_UITick", 0.5f, 0.8f);
            }
        }
        return;
    }
    // The drawer's pull, by any hand that isn't the one holding the card (CH:1596): a free hand's fist takes it while a
    // card is held.
    if (!(holding_card && card_hand_ == h) && try_take_drawer(h, fist)) return;
    if (holding_card) {
        // the holding hand's other gesture is swallowed (CH:1597); a free fist may still take the hourglass (PC:2594-2602)
        if (card_hand_ != h && fist) try_take_hourglass(h, true);
        return;
    }
    if (hg_hand_ == h || wheel_hand_ == h || (!dragging_piece_id_.empty() && piece_hand_ == h)) return;   // this hand is busy

    // Your cards back off the felt pad: the fan hand's pinch or fist at it (TakeCardsBack, CH:1218-1234, 1598).
    if (take_cards_back(h, fist)) return;
    // Cards answer the pick hand's pinch or fist (PickPressed, CH:1593-1643; GrabPressed, PC:2568), on any turn: picked on the
    // rival's, the card says to wait for yours (CH:2506-2509) and goes back to the fan when it is let go.
    if (h == pick_hand() && try_pick_card(h, fist, input)) return;

    // A set J turned over waits for its monster: the pinch picks the nearest of yours, within 1.2 tiles; at the card itself
    // it is picked up again; at nothing, the cast still waits (PC:2349-2373).
    if (!fist && !pending_spell_id_.empty() && my_turn) {
        const auto* set = WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(pending_spell_id_));
        const glm::vec3 hp = glm::vec3(glm::inverse(board_to_world()) * glm::vec4(d.pinch, 1.0f));
        const WarlokCore::FPiece* target = nullptr;
        float best = 1.2f;
        bool at_card = false;
        if (set && (hp.z - kTileTop) / kTile <= 4.0f + kPieceGrowTiles) {
            auto plan = [&](const WarlokCore::FPiece& p) { return glm::length(glm::vec2(hp.x - (p.X - 3) * kTile, hp.y - (p.Y - 3) * kTile)) / kTile; };
            for (const auto* mon : WarlokCore::MonstersOf(duel_, 0)) {
                if (plan(*mon) <= best) { best = plan(*mon); target = mon; }
            }
            if (plan(*set) <= best) { at_card = plan(*set) <= kPieceReach; target = nullptr; }
        }
        if (target && set) {
            const FString sid = set->Id, tid = target->Id;
            pending_spell_id_.clear();
            apply_player_action(WarlokCore::FAction::Flip(sid, tid));
            selected_piece_id_.clear();
            return;
        }
        if (!at_card && set) {
            toast(ui::fstr_to_utf8(WarlokCore::RoyalCardName(set->Card).ToUpper()) + ": PINCH YOUR MONSTER");   // PC:2503-2507
        } else {
            pending_spell_id_.clear();
        }
        if (!at_card) return;
    }

    // The MENU plaque (XT:907-912, PC:2375-2384): a pinch with the fingertip at it opens the pause menu.
    if (!fist) {
        const glm::vec3 dd = d.tip - (menu_plaque_world() - glm::vec3(0.0f, 0.0035f, 0.0f));
        if (glm::length(glm::vec2(dd.x, dd.z)) < 0.07f && std::fabs(dd.y) < 0.045f) {
            handle_ui_button("duel_pause");
            return;
        }
    }

    // A piece under the hand (PC:2430-2446, 2576-2593): yours is picked up and carried, a rival's is lifted to look at.
    if (dragging_piece_id_.empty() && my_turn) {
        bool refused = false;
        if (const auto* own = piece_at_hand(h, fist, false, &refused)) {
            begin_piece_carry(*own, h, fist, false);
            return;
        }
        if (!d.ray) {
            if (const auto* theirs = piece_at_hand(h, fist, true, nullptr)) {
                begin_piece_carry(*theirs, h, fist, true);
                return;
            }
        }
        // A pinch or a fist at one of your pieces the lesson's step doesn't move: nothing lifts (GM:2128-2139; Unreal's
        // hands find no piece there, PC:443). The toast says what the step wants, in the words Unreal's 2D screen gives
        // the same miss (WarlokPlayerController.cpp:691-699); its XR is silent here.
        if (refused) {
            if (const auto st = rail_step(); st.IsLesson()) {
                toast("FIRST, " + ui::fstr_to_utf8(FString(WarlokCore::RailStepTitle(st))));
                if (audio_) audio_->play_sfx("S_UIBack", 0.6f);
                WARLOK_LOG_INFO("RAILS piece refused at the pick: FIRST, %s", ui::fstr_to_utf8(FString(WarlokCore::RailStepTitle(st))).c_str());
                return;
            }
        }
    }

    // On the rival's turn a pinch at one of their pieces only opens its card, or closes it (PC:2440-2444); nothing is lifted.
    if (!my_turn && !fist && dragging_piece_id_.empty()) {
        if (const auto* theirs = piece_at_hand(h, false, true, nullptr)) {
            inspect_piece(inspecting(ui::fstr_to_utf8(theirs->Id)) ? nullptr : theirs, false);
            return;
        }
    }

    // The hourglass (a pinch or a fist) and the turntable (PC:2447-2450, 2594-2602).
    if (try_take_hourglass(h, fist)) return;
    if (try_take_wheel(h, fist)) return;

    if (fist) return;
    if (d.ray) {
        controller_pressed(h, input);
        return;
    }
    // With a piece picked, a pinch at one of its lit squares moves it there (PC:2423, 2482); else, with a card open to
    // read, that pinch only closes it (PC:2495-2499: "pinch it again, or anything else, to put it away"); else in empty air
    // the pick is dropped (HandleBoardHit with nothing hit, WarlokPlayerController.cpp:586-590).
    if (my_turn && !selected_piece_id_.empty()) {
        int sx = -1, sy = -1;
        if (selected_piece_square(h, sx, sy)) {
            const std::string pid = selected_piece_id_;
            const auto* att = WarlokCore::FindPiece(duel_, ui::utf8_to_fstr(pid));
            const auto* occ = WarlokCore::PieceAt(duel_, sx, sy);
            if (att && att->Kind == WarlokCore::EPieceKind::Leader && occ && occ->Owner == 0 && occ->Id != att->Id &&
                (leader_crush_bx_ != sx || leader_crush_by_ != sy)) {
                leader_crush_bx_ = sx;
                leader_crush_by_ = sy;
                duel_banner_text_ = "CONFIRM LEADER CRUSH";
                duel_sub_text_ = "Move your Leader there again to sacrifice your unit.";
                duel_banner_timer_ = 2.4f;
                duel_hud_dirty_ = true;
                return;
            }
            WARLOK_LOG_INFO("INPUT picked piece %s: a pinch at its square (%d, %d) moves it there", pid.c_str(), sx, sy);
            if (!apply_player_action(WarlokCore::FAction::MoveTo(ui::utf8_to_fstr(pid), sx, sy))) selected_piece_id_.clear();
            return;
        }
    }
    if (duel_inspect()) {
        inspect_piece(nullptr, false);
        WARLOK_LOG_INFO("INPUT hand %d: that pinch only closed the card", h);
        return;
    }
    if (my_turn && !selected_piece_id_.empty()) {
        selected_piece_id_.clear();
        if (audio_) audio_->play_sfx("S_UIBack", 0.35f);
        duel_hud_dirty_ = true;
    }
}

// The desktop preview's mouse, its ray on the board: the hourglass, a picked card played there (the number keys), a picked
// piece moved or switched, a piece picked up, a rival's card read. (Unreal keeps this path behind warlok.XR.Lasers; on a
// headset hands and controllers touch, PC:538-541.)
void WarlokXrGame::controller_pressed(int h, const xr::XrFrameInput& input) {
    const DuelHand& d = dh_[h];
    const auto& p0_hand = duel_.Players[0].Hand;
    if (duel_.Current != 0) return;
    float hg_t = 0.0f;
    if (ray_intersect_sphere(Ray{ d.aim_o, d.aim_d }, hourglass_world(), 0.055f, hg_t)) {
        apply_player_action(WarlokCore::FAction::EndTurn());
        return;
    }
    int bx = -1, by = -1;
    if (!hand_ray_square(h, bx, by, nullptr)) return;
    const auto* clicked_piece = WarlokCore::PieceAt(duel_, bx, by);

    // A. The desktop preview's number keys picked a fan card (quick_card_slot): this click plays it here. Nothing in XR sets
    // a selected card. On rails only the lesson's own square takes it, as a card carried there.
    if (selected_hand_idx_ >= 0 && selected_hand_idx_ < p0_hand.Num()) {
        const auto& card = p0_hand[selected_hand_idx_];
        const WarlokCore::FAction act = card_drop_action(card, bx, by, nullptr);
        std::string why;
        if (rail_refuses_drop(bx, by, act, &why)) {
            toast(why);
            if (audio_) audio_->play_sfx("S_UIBack", 0.6f);
        } else {
            apply_player_action(act);
        }
        return;
    }

    // B. Tap-to-move selected piece
    if (!selected_piece_id_.empty()) {
        if (clicked_piece && ui::fstr_to_utf8(clicked_piece->Id) == selected_piece_id_) {
            if (clicked_piece->bFaceDown) apply_player_action(WarlokCore::FAction::Flip(clicked_piece->Id));
            else apply_player_action(WarlokCore::FAction::Toggle(clicked_piece->Id));
            selected_piece_id_.clear();
            return;
        }
        if (apply_player_action(WarlokCore::FAction::MoveTo(ui::utf8_to_fstr(selected_piece_id_), bx, by))) return;
    }

    // C. Pick up own piece to drag (or a rival's piece to read its card). Only a piece you can take now (GM:2128-2139): on
    // rails the step's own, and never one with nothing left to do this turn.
    if (clicked_piece && clicked_piece->Owner == 0 && !can_select_piece(*clicked_piece)) {
        selected_piece_id_.clear();
        if (const auto st = rail_step(); st.IsLesson()) {
            toast("FIRST, " + ui::fstr_to_utf8(FString(WarlokCore::RailStepTitle(st))));
            if (audio_) audio_->play_sfx("S_UIBack", 0.6f);
        }
    } else if (clicked_piece && clicked_piece->Owner == 0) {
        begin_piece_carry(*clicked_piece, h, false, false);
    } else if (clicked_piece && clicked_piece->Owner == 1) {
        // A rival's piece: its card and DetailForPiece (a hidden one shows its back and what the rules allow); again, put away.
        inspect_piece(inspecting(ui::fstr_to_utf8(clicked_piece->Id)) ? nullptr : clicked_piece, false);
    } else {
        selected_piece_id_.clear();
    }
}

} // namespace warlok::game
