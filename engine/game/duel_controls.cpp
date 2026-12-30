// The duel's controls on the table's props, as Unreal's XR duel has them (2026-12-04; docs/UNREAL_PLAY_SPEC.md sections 1-2,
// from WarlokXRDuelControls.cpp, WarlokXRCardHand.cpp, WarlokXRPlayerController.cpp). There is no floating button panel:
// the hourglass ends the turn, the MENU plaque pauses, the fusion drawer stages and fuses, a held card turns over with
// the hand and the free hand's pinch sets it in defence. Messages are toasts; the coach's words are a plate in view.

#include "game/warlok_xr_game.h"
#include "game/ue_space.h"
#include "core/motion.h"
#include "core/log.h"
#include "WarlokPlays.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace warlok::game {

namespace {

constexpr float kSetFloorZ = -1051.5f;
constexpr float kTmUu = 1400.0f;

std::string upper(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

glm::vec3 WarlokXrGame::engine_to_tm(const glm::vec3& p) const {
    const glm::vec4 u = glm::inverse(set_place() * ue::to_engine()) * glm::vec4(p, 1.0f);
    return { u.x / kTmUu, u.y / kTmUu, (u.z - kSetFloorZ) / kTmUu };
}

// The drawer's brass pull, at its front (+X out of the plinth, 3.6 table cm) along U = (cos -125, sin -125).
glm::vec3 WarlokXrGame::drawer_pull_world() const {
    const float a = glm::radians(-125.0f);
    const glm::vec2 u(std::cos(a) * side_sign(), std::sin(a));
    const float open = 0.36f * drawer_slide_;
    return tm_world({ u.x * (0.55f + open + 0.036f), u.y * (0.55f + open + 0.036f), 0.638f + 0.03f });
}

// The fused stack over the shut drawer (CH:211, 1244-1254): along U at 0.64 table metres, 0.84 up, facing the eye, the
// cards fanned 5 degrees and 0.15 cm apart.
WorldQuad WarlokXrGame::fusion_stack_quad(int k, int n) const {
    const float a = glm::radians(-125.0f);
    const glm::vec2 u(std::cos(a) * side_sign(), std::sin(a));
    WorldQuad q;
    const glm::vec3 c = tm_world({ u.x * 0.64f, u.y * 0.64f, 0.84f });
    q.normal = glm::normalize(fan_eye_ - c);
    glm::vec3 up = glm::vec3(0, 1, 0) - q.normal * q.normal.y;
    up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0, 0, -1);
    const glm::vec3 right = glm::normalize(glm::cross(up, q.normal));
    const float phi = glm::radians((k - (n - 1) * 0.5f) * 5.0f);
    q.up = up * std::cos(phi) + right * std::sin(phi);
    q.right = glm::normalize(glm::cross(q.up, q.normal));
    q.width = 0.09f;
    q.height = 0.09f * 1024.0f / 734.0f;
    q.center = c + q.normal * (k * 0.0015f);
    return q;
}

// The stack carried in the hand (CH:1261-1304): up the hand from the pinch, facing the eye, fanned 7 degrees a card.
WorldQuad WarlokXrGame::bundle_card_quad(int k, int n) const {
    WorldQuad q;
    q.normal = glm::normalize(fan_eye_ - dragging_card_pos_);
    glm::vec3 up = glm::vec3(0, 1, 0) - q.normal * q.normal.y;
    up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0, 0, -1);
    const glm::vec3 right = glm::normalize(glm::cross(up, q.normal));
    const float phi = glm::radians((k - (n - 1) * 0.5f) * 7.0f);
    q.up = up * std::cos(phi) + right * std::sin(phi);
    q.right = glm::normalize(glm::cross(q.up, q.normal));
    q.width = 0.09f;
    q.height = 0.09f * 1024.0f / 734.0f;
    q.center = dragging_card_pos_ + q.up * (q.height * 0.5f) + q.normal * (k * 0.0015f);
    return q;
}

void WarlokXrGame::toast(const std::string& text) {
    toast(text, ui::Color::hex(0xF0D890));   // gold (WarlokDS::Col::GoldHi) unless the callout has its own colour
}

// DuelControls::Toast(Text, Color) (DC:947-963): one at a time, the newest replaces it, 3 s, in the callout's colour.
void WarlokXrGame::toast(const std::string& text, ui::Color col) {
    toast_text_ = text;
    toast_col_ = col;
    toast_t_ = 3.0f;
}

// --- The first match on rails (Rules/WarlokRails.h) ---------------------------------------------------------------------
// Unreal locks the script where the hand reaches, not where it lets go: a card the step doesn't want isn't picked
// (WarlokXRCardHand.cpp:1563-1591), only the lesson's square takes the held card (:1988-1992), only the step's piece lifts
// and only to the step's square (WarlokDuelGameMode.cpp:2128-2157). The rules' own check at the action stays (:1453-1463).

// Every duel start, new or resumed (GM:592-606): the first table of a run, tips on, the rails not walked yet. A resumed
// duel keeps its deal; one already past its five turns is off them.
void WarlokXrGame::begin_rails(bool resumed) {
    rails_active_ = settings_.tips_enabled && !settings_.tutorial_done && run_.Node == 0 && !handsim_mode_;
    if (!WarlokCore::GAllowFaceDown && !WarlokCore::RailsV2()) rails_active_ = false;   // lesson 2 sets a card face-down
    if (rails_active_ && duel_.Players[0].TurnsTaken >= WarlokCore::RailTurns) rails_active_ = false;
    if (rails_active_ && !resumed) WarlokCore::RailDeal(duel_);
    rail_drawer_turn_ = -1;
    rail_step_valid_ = false;
    if (rails_active_) {
        WARLOK_LOG_INFO("RAILS on (%s), your turn %d of %d; the coach's count is %d of %d", resumed ? "resumed" : "stacked deal",
                        duel_.Players[0].TurnsTaken + 1, WarlokCore::RailTurns, settings_.coach_turns, kCoachTurnsToLearn);
    }
}

bool WarlokXrGame::rails_on() const {
    return rails_active_ && !duel_.IsOver() && duel_.Players[0].TurnsTaken < WarlokCore::RailTurns;
}

// The step follows from the state alone (GM:2225-2240), so it is worked out once per state: the words, the gold hand, the
// board's marks and every pick ask for it each frame.
const WarlokCore::FRailStep& WarlokXrGame::rail_step() const {
    static const WarlokCore::FRailStep kNone;
    if (!rails_on()) return kNone;
    uint64_t k = 1469598103934665603ull;
    auto mix = [&k](uint64_t v) { k = (k ^ v) * 1099511628211ull; };
    const auto& me = duel_.Players[0];
    mix(static_cast<uint64_t>(duel_action_count_));
    mix(static_cast<uint64_t>(duel_.Turn * 2 + duel_.Current));
    mix(static_cast<uint64_t>(me.TurnsTaken * 2 + (me.bCardPlayed ? 1 : 0)));
    mix(static_cast<uint64_t>(me.Hand.Num() * 64 + duel_.Pieces.Num()));
    for (const auto& c : me.Hand) {
        mix(static_cast<uint64_t>(c.Rank * 8 + static_cast<int>(c.Suit)));
        for (int32 i = 0; i < c.Id.Len(); ++i) mix(static_cast<uint64_t>(c.Id[i]));
    }
    for (const auto& p : duel_.Pieces) {
        mix(static_cast<uint64_t>(((p.X + 1) * 16 + (p.Y + 1)) * 16 + (p.bActed ? 1 : 0) + (p.bFaceDown ? 2 : 0) + (p.Owner ? 4 : 0) + (p.bSick ? 8 : 0)));
    }
    if (!rail_step_valid_ || k != rail_step_key_) {
        rail_step_cache_ = WarlokCore::RailStep(duel_);
        rail_step_key_ = k;
        rail_step_valid_ = true;
    }
    return rail_step_cache_;
}

// Five turns walked (GM:1517-1521): the rails are done for good. The coach goes on until its count reaches 8
// (settings_.coach_turns, counted through the rails: apply_player_action).
void WarlokXrGame::rails_after_action() {
    if (!rails_active_ || duel_.Players[0].TurnsTaken < WarlokCore::RailTurns) return;
    rails_active_ = false;
    rail_step_valid_ = false;
    settings_.tutorial_done = true;
    settings_.coach_turns = std::max(settings_.coach_turns, kCoachTurnsToLearn);
    save_store_.save_settings(settings_);
    WARLOK_LOG_INFO("RAILS done (five turns walked); helper text hidden for future games");
}

// TIPS (WarlokTips::SetOn, WarlokTips.cpp:142-149). On again, everything it teaches starts from the beginning: the coach's
// count, the gold hand at START and the first match's rails.
void WarlokXrGame::set_tips(bool on) {
    const bool was = settings_.tips_enabled;
    settings_.tips_enabled = on;
    if (on && !was) {
        settings_.coach_turns = 0;
        settings_.first_launch_done = false;
        settings_.tutorial_done = false;
        settings_.tips_seen = 0;               // the case's tips again (TipsSeen)
        settings_.start_hand_shown = false;    // and the gold hand at START (StartHandShown)
    }
    save_store_.save_settings(settings_);
    WARLOK_LOG_INFO("TIPS %s", on ? (was ? "on" : "on (from the start)") : "off");
}

// What the rails count as picked (TE:299-321): the drawer's cards, in the order they were laid in; a one-card lesson counts
// the card in your hand too, so its words step on at the pinch.
TArray<int32> WarlokXrGame::rail_picked(const WarlokCore::FRailStep& st, bool with_held) const {
    TArray<int32> picked;
    const auto& hand = duel_.Players[0].Hand;
    for (const auto& id : drawer_card_ids_) {
        for (int32 i = 0; i < hand.Num(); ++i) {
            if (ui::fstr_to_utf8(hand[i].Id) == id) { picked.AddUnique(i); break; }
        }
    }
    const bool drawer_lesson = st.Lesson == WarlokCore::ERailLesson::Fusion || st.Lesson == WarlokCore::ERailLesson::Burn;
    if (with_held && !drawer_lesson && dragging_card_idx_ >= 0 && dragging_card_idx_ < hand.Num()) picked.AddUnique(dragging_card_idx_);
    return picked;
}

// RefuseRailPick (CH:1582-1591): the card stays where it is, with the back sound, a pulse in the hand and what the lesson
// wants instead on the toast.
bool WarlokXrGame::refuse_rail_pick(int hand_idx, int hand) {
    if (!rails_on()) return false;
    const auto& cards = duel_.Players[0].Hand;
    if (hand_idx < 0 || hand_idx >= cards.Num()) return false;
    FString why;
    if (WarlokCore::RailCardPick(duel_, hand_idx, rail_picked(rail_step(), false), why)) return false;
    if (audio_) audio_->play_sfx("S_UIBack", 0.6f);
    if (xr_session_) xr_session_->trigger_haptic(hand, 0.4f, 50.0f);
    toast(upper(ui::fstr_to_utf8(why)));
    WARLOK_LOG_INFO("RAILS pick %s refused: %s", ui::fstr_to_utf8(cards[hand_idx].Id).c_str(), ui::fstr_to_utf8(why).c_str());
    return true;
}

// RailFilterPlays (RL:849-874) for one square: on rails only the step's own square takes the held card(s), once they are the
// lesson's own play. `why`: at that square the flip it still needs or the cards still to pick, anywhere else the lesson.
bool WarlokXrGame::rail_refuses_drop(int bx, int by, const WarlokCore::FAction& act, std::string* why) const {
    const auto& st = rail_step();
    if (!st.IsLesson()) return false;
    const bool at_to = st.IsCardLesson() && bx == st.To.X && by == st.To.Y;
    FString allow_why;
    if (at_to && WarlokCore::RailAllows(duel_, act, allow_why)) return false;
    if (why) {
        std::string at;
        if (WarlokCore::GAllowFaceDown && at_to && st.Lesson == WarlokCore::ERailLesson::SummonFaceDown) at = "FLIP IT FACE-DOWN FIRST";
        else if (WarlokCore::GAllowFaceDown && at_to && st.Lesson == WarlokCore::ERailLesson::Summon) at = "FLIP IT FACE-UP FIRST";
        else if (at_to && st.Cards.Num() > 1) at = "FIRST, PICK THE OTHER GLOWING CARDS";
        *why = at.empty() ? "FIRST, " + ui::fstr_to_utf8(FString(WarlokCore::RailStepTitle(st))) : at;
    }
    return true;
}

// CanSelectPiece (GM:2128-2139): yours on your turn; on rails only the step's own piece, on a move step; and only one that
// can still act, or a monster that can still be turned face-up or back to attack.
bool WarlokXrGame::can_select_piece(const WarlokCore::FPiece& p) const {
    if (p.Owner != duel_.Current) return false;
    if (p.Owner == 0) {
        const auto& st = rail_step();
        if (st.IsLesson() && !(st.IsMoveLesson() && p.X == st.From.X && p.Y == st.From.Y)) return false;
    }
    if (WarlokCore::CanAct(duel_, p)) return true;
    return p.Kind == WarlokCore::EPieceKind::Monster && WarlokCore::CanChangeFace(duel_, p) && (p.bFaceDown || p.bDefSwitched);
}

// GetLegalMovesFor (GM:2141-2157): a piece that can still move has its squares; on rails the step's piece has the step's
// square alone and every other piece none.
TArray<WarlokCore::FSquare> WarlokXrGame::legal_moves_for(const WarlokCore::FPiece& p) const {
    TArray<WarlokCore::FSquare> out;
    if (!WarlokCore::CanAct(duel_, p)) return out;
    out = WarlokCore::LegalMoves(duel_, p);
    if (const auto& st = rail_step(); st.IsLesson() && p.Owner == 0) {
        TArray<WarlokCore::FSquare> only;
        if (st.IsMoveLesson() && p.X == st.From.X && p.Y == st.From.Y) {
            for (const auto& q : out) if (q.X == st.To.X && q.Y == st.To.Y) only.Add(q);
        }
        out = only;
    }
    return out;
}

// The props in a hand (the hourglass, the drawer, the turntable), the open drawer filling itself and the cards a pinch takes
// are in duel_hands.cpp, a hand at a time.

// Paints a crisp, anti-aliased obsidian-and-gold upward-pointing arrow badge ONCE for the tutorial directional cue
// (Playtest 29). Rotated smoothly in 3D each frame with zero per-frame CPU rasterization.
void WarlokXrGame::init_look_arrow() {
    if (look_arrow_ready_) return;
    constexpr uint32_t kSize = 192;
    if (!look_arrow_canvas_.init(tex_mgr_, &fonts_, kSize, kSize)) return;
    look_arrow_canvas_.clear(ui::Color::rgba(0, 0, 0, 0));
    uint8_t* px = look_arrow_canvas_.pixels();
    const float half = static_cast<float>(kSize) * 0.5f;
    const float aa = 2.2f / half;

    // Signed distance to upward-pointing arrow (head triangle + shaft) in normalized [-1, 1] space (+ny = UP).
    auto arrow_sdf = [](float x, float y) -> float {
        // Shaft box: |x| <= 0.16, y in [-0.54, +0.10]
        const float sx = std::fabs(x) - 0.16f;
        const float sy = std::max(y - 0.10f, -0.54f - y);
        const float d_shaft = std::hypot(std::max(sx, 0.0f), std::max(sy, 0.0f)) + std::min(std::max(sx, sy), 0.0f);
        // Arrowhead triangle: apex (0, 0.62), base corners (-0.48, 0.04) and (+0.48, 0.04)
        const float ax = std::fabs(x);
        const float e_dx = 0.48f, e_dy = -0.58f;   // edge from apex (0, 0.62) to right corner (0.48, 0.04)
        const float e_len = std::hypot(e_dx, e_dy);
        // Outward normal of right slanted edge: (-e_dy, e_dx) / e_len = (+0.58, +0.48) / e_len
        const float d_slant = ((ax - 0.0f) * (-e_dy) + (y - 0.62f) * e_dx) / e_len;
        const float d_base = 0.04f - y;
        float d_head = std::max(d_slant, d_base);
        // Exact corner distances outside obtuse/acute tips for crisp AA
        if (d_slant > 0.0f && y > 0.62f) d_head = std::hypot(ax, y - 0.62f);
        else if (d_slant > 0.0f && d_base > 0.0f) d_head = std::hypot(ax - 0.48f, y - 0.04f);
        return std::min(d_shaft, d_head);
    };

    auto smooth = [](float edge0, float edge1, float v) {
        const float t = std::clamp((v - edge0) / (edge1 - edge0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };

    auto over = [](float& dr, float& dg, float& db, float& da, float sr, float sg, float sb, float sa) {
        const float out_a = sa + da * (1.0f - sa);
        if (out_a > 1e-5f) {
            dr = (sr * sa + dr * da * (1.0f - sa)) / out_a;
            dg = (sg * sa + dg * da * (1.0f - sa)) / out_a;
            db = (sb * sa + db * da * (1.0f - sa)) / out_a;
        }
        da = out_a;
    };

    for (uint32_t y = 0; y < kSize; ++y) {
        const float ny = (half - (static_cast<float>(y) + 0.5f)) / half;
        for (uint32_t x = 0; x < kSize; ++x) {
            const float nx = ((static_cast<float>(x) + 0.5f) - half) / half;
            const float r = std::hypot(nx, ny);
            float cr = 0.0f, cg = 0.0f, cb = 0.0f, ca = 0.0f;

            // Dark obsidian disc (#0E0A08 @ 0.92) + brass rim (#C09852)
            const float disc_cov = 1.0f - smooth(0.92f - aa, 0.92f + aa, r);
            if (disc_cov > 0.0f) {
                const float rim_t = smooth(0.82f - aa, 0.82f + aa, r);
                const float br = glm::mix(14.0f / 255.0f, 192.0f / 255.0f, rim_t);
                const float bg = glm::mix(10.0f / 255.0f, 152.0f / 255.0f, rim_t);
                const float bb = glm::mix(8.0f / 255.0f, 82.0f / 255.0f, rim_t);
                const float ba = glm::mix(0.92f, 1.0f, rim_t) * disc_cov;
                over(cr, cg, cb, ca, br, bg, bb, ba);
            }

            // Soft drop shadow behind arrow
            const float sh_d = arrow_sdf(nx - 0.02f, ny + 0.03f);
            const float sh_cov = (1.0f - smooth(-aa * 1.5f, aa * 2.5f, sh_d)) * 0.55f;
            if (sh_cov > 0.0f) over(cr, cg, cb, ca, 0.0f, 0.0f, 0.0f, sh_cov);

            // Bright gold arrow (#F5D993)
            const float ad = arrow_sdf(nx, ny);
            const float a_cov = 1.0f - smooth(-aa, aa, ad);
            if (a_cov > 0.0f) over(cr, cg, cb, ca, 245.0f / 255.0f, 217.0f / 255.0f, 147.0f / 255.0f, a_cov);

            uint8_t* dst = &px[(y * kSize + x) * 4];
            dst[0] = static_cast<uint8_t>(std::lround(std::clamp(cr, 0.0f, 1.0f) * 255.0f));
            dst[1] = static_cast<uint8_t>(std::lround(std::clamp(cg, 0.0f, 1.0f) * 255.0f));
            dst[2] = static_cast<uint8_t>(std::lround(std::clamp(cb, 0.0f, 1.0f) * 255.0f));
            dst[3] = static_cast<uint8_t>(std::lround(std::clamp(ca, 0.0f, 1.0f) * 255.0f));
        }
    }
    look_arrow_canvas_.commit();
    if (tex_mgr_ && look_arrow_canvas_.texture_id() != render::kInvalidTexture) {
        tex_mgr_->set_clamp(look_arrow_canvas_.texture_id(), true);
    }
    look_arrow_ready_ = true;
}

// Where the active tutorial step wants the player to look right now (Playtest 29 directional look arrow).
bool WarlokXrGame::tutorial_look_target(glm::vec3& out_world) const {
    if (screen_ != XrScreen::Duel || duel_.Current != 0 || battle_.active || pause_open_ || duel_.IsOver()) return false;
    const auto& hand = duel_.Players[0].Hand;
    if (rails_on()) {
        const auto rstep = rail_step();
        if (!rstep.IsLesson()) return false;
        switch (rstep.Lesson) {
            case WarlokCore::ERailLesson::EndTurn:
                out_world = hourglass_world();
                return true;
            case WarlokCore::ERailLesson::Summon:
            case WarlokCore::ERailLesson::SummonFaceDown:
            case WarlokCore::ERailLesson::Spell:
                if (dragging_card_idx_ >= 0 || dragging_bundle_) {
                    if (rstep.To.X >= 0) { out_world = board_square_world(rstep.To.X, rstep.To.Y, 0.06f); return true; }
                    return false;
                }
                if (rstep.Cards.Num() > 0 && hand.IsValidIndex(rstep.Cards[0])) {
                    out_world = hand_card_quad(rstep.Cards[0], hand.Num(), 0.0f, false).center;
                    return true;
                }
                return false;
            case WarlokCore::ERailLesson::Fusion:
            case WarlokCore::ERailLesson::Burn: {
                const TArray<int32> in_tray = rail_picked(rstep, false);
                bool ready = false;
                if (rstep.Lesson == WarlokCore::ERailLesson::Burn) {
                    ready = rstep.Cards.Num() > 0 && in_tray.Contains(rstep.Cards[0]) && in_tray.Num() >= 2;
                } else {
                    int missing = 0;
                    for (const int32 ci : rstep.Cards) missing += in_tray.Contains(ci) ? 0 : 1;
                    ready = missing == 0 && in_tray.Num() > 0;
                }
                const bool drawn = drawer_slide_ >= 0.9f;
                if (dragging_bundle_) {
                    if (rstep.To.X >= 0) { out_world = board_square_world(rstep.To.X, rstep.To.Y, 0.06f); return true; }
                    return false;
                }
                if (dragging_card_idx_ >= 0) {
                    if (!ready && drawn) { out_world = bed_card_quad(std::min<int>(in_tray.Num(), 4)).center; return true; }
                    if (ready && !drawn && rstep.To.X >= 0) { out_world = board_square_world(rstep.To.X, rstep.To.Y, 0.06f); return true; }
                    out_world = drawer_pull_world();
                    return true;
                }
                if (!ready && !drawn) { out_world = drawer_pull_world(); return true; }
                if (!ready && drawn) {
                    int next_ci = -1;
                    for (const int32 ci : rstep.Cards) {
                        if (!in_tray.Contains(ci) && hand.IsValidIndex(ci)) { next_ci = ci; break; }
                    }
                    if (next_ci < 0) {
                        const auto demo = WarlokCore::RailDemo(duel_, rstep, in_tray);
                        if (hand.IsValidIndex(demo.HandIndex)) next_ci = demo.HandIndex;
                    }
                    if (next_ci >= 0) { out_world = hand_card_quad(next_ci, hand.Num(), 0.0f, false).center; return true; }
                    return false;
                }
                if (ready && drawn) { out_world = drawer_pull_world(); return true; }
                out_world = fusion_stack_quad(0, std::max<int>(1, in_tray.Num())).center;
                return true;
            }
            case WarlokCore::ERailLesson::Move:
            case WarlokCore::ERailLesson::Battle:
                if (!dragging_piece_id_.empty() || !selected_piece_id_.empty()) {
                    if (rstep.To.X >= 0) { out_world = board_square_world(rstep.To.X, rstep.To.Y, 0.06f); return true; }
                    return false;
                }
                if (rstep.From.X >= 0) { out_world = board_square_world(rstep.From.X, rstep.From.Y, 0.08f); return true; }
                return false;
            default:
                return false;
        }
    }
    if (coach_on()) {
        const auto demo = WarlokCore::CoachDemo(duel_, 0, WarlokCore::CoachStep(WarlokCore::TurnLeft(duel_, 0)));
        if (!demo.IsValid()) return false;
        if (demo.Step == WarlokCore::ECoachStep::EndTurn) { out_world = hourglass_world(); return true; }
        if (demo.Step == WarlokCore::ECoachStep::PlayCard) {
            if ((dragging_card_idx_ >= 0 || dragging_bundle_) && demo.To.X >= 0) { out_world = board_square_world(demo.To.X, demo.To.Y, 0.06f); return true; }
            if (hand.IsValidIndex(demo.HandIndex)) { out_world = hand_card_quad(demo.HandIndex, hand.Num(), 0.0f, false).center; return true; }
        } else if (demo.Step == WarlokCore::ECoachStep::MoveUnits) {
            if ((!dragging_piece_id_.empty() || !selected_piece_id_.empty()) && demo.To.X >= 0) { out_world = board_square_world(demo.To.X, demo.To.Y, 0.06f); return true; }
            if (demo.From.X >= 0) { out_world = board_square_world(demo.From.X, demo.From.Y, 0.08f); return true; }
        }
    }
    return false;
}

// The teacher's words plate (TE:26, 129-225, 410-448): 46 cm wide, 90 cm out along your gaze with its pitch + 9 degrees
// (held to -55..15), following the head softly; concise 2-line tutorial text + directional look arrow above (Playtest 29).
void WarlokXrGame::render_words_plate(float dt) {
    std::string text;
    if (duel_tip_ >= 0 && !duel_tip_text_.empty()) {
        // A first-time tip takes the coach's plate for its reading time; the coach's step comes back after it
        // (WarlokXRDuelControls.cpp:965-977: Teacher->SetTip; duel_tips.cpp).
        text = duel_tip_text_;
    } else if (duel_.Current == 0 && !duel_.IsOver()) {
        if (rails_on()) {
            const auto rstep = rail_step();
            if (rstep.IsLesson()) {
                // Keep tutorial text crisp and large (2 lines: title + exact XR action; drop verbose Why paragraph).
                const auto picked = rail_picked(rstep, true);
                const auto rp = WarlokCore::RailLivePrompt(duel_, rstep, picked, place_face_down_,
                                                           !selected_piece_id_.empty() || !dragging_piece_id_.empty(),
                                                           true, drawer_slide_ >= 0.9f, WarlokRun::CurrentNode(run_).RivalName);
                std::string action = ui::fstr_to_utf8(rp.Action);
                if (rstep.Lesson == WarlokCore::ERailLesson::Fusion || rstep.Lesson == WarlokCore::ERailLesson::Burn) {
                    const TArray<int32> in_tray = rail_picked(rstep, false);
                    bool ready = false;
                    if (rstep.Lesson == WarlokCore::ERailLesson::Burn) {
                        ready = rstep.Cards.Num() > 0 && in_tray.Contains(rstep.Cards[0]) && in_tray.Num() >= 2;
                    } else {
                        int missing = 0;
                        for (const int32 ci : rstep.Cards) missing += in_tray.Contains(ci) ? 0 : 1;
                        ready = missing == 0 && in_tray.Num() > 0;
                    }
                    const bool drawn = drawer_slide_ >= 0.9f;
                    if (dragging_bundle_) action = "DROP THE FUSION ON THE GLOWING SQUARE";
                    else if (!ready && !drawn) action = "PULL OPEN THE FUSION DRAWER";
                    else if (!ready && drawn && dragging_card_idx_ >= 0) action = "DROP THE CARD INTO THE FUSION DRAWER";
                    else if (ready && drawn) action = "SLIDE THE FUSION DRAWER SHUT";
                    else if (ready && !drawn) action = "PINCH THE FUSED CARDS";
                }
                text = ui::fstr_to_utf8(rp.Title);
                if (!action.empty()) text += "\n" + action;
            }
        } else if (coach_on()) {
            const auto left = WarlokCore::TurnLeft(duel_, 0);
            const auto step = WarlokCore::CoachStep(left);
            if (step != WarlokCore::ECoachStep::None) {
                text = "STEP " + std::to_string(static_cast<int>(step)) + " OF 3  \xC2\xB7  " + ui::fstr_to_utf8(FString(WarlokCore::CoachTitle(step))) +
                       "\n" + ui::fstr_to_utf8(FString(WarlokCore::CoachHowTo(step, true)));
            }
        }
    }
    const bool holding = dragging_card_idx_ >= 0 || dragging_bundle_ || !dragging_piece_id_.empty();
    const float goal = text.empty() ? 0.0f : (holding && !rails_on() ? 0.35f : 1.0f);
    words_a_ = settings_.reduced_motion ? goal : words_a_ + (goal - words_a_) * (1.0f - std::exp(-4.6f * dt / (goal > words_a_ ? 0.22f : 0.12f)));
    if (!text.empty()) paint_sign(sign_words_, upper(text), ui::Color::hex(0xF0D890));
    const glm::vec3 f = last_head_forward_;
    const float yaw = std::atan2(f.x, -f.z);
    float pitch = std::clamp(std::asin(std::clamp(f.y, -1.0f, 1.0f)) + glm::radians(9.0f), glm::radians(-55.0f), glm::radians(15.0f));
    // kept above the rival's chip sign in view (TE:182-225), at most 28 degrees up
    {
        const glm::vec3 d = rival_sign_top_ - fan_eye_;
        const float sign_elev = std::atan2(d.y, glm::length(glm::vec2(d.x, d.z)));
        const float half = std::atan2(sign_words_.wcm / 100.0f * sign_words_.draw_h / sign_words_.draw_w * 0.5f, 0.9f);
        if (glm::length(d) > 0.01f) pitch = std::min(std::max(pitch, sign_elev + half + glm::radians(1.0f)), glm::radians(28.0f));
    }
    const glm::vec3 dir(std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch));
    const glm::vec3 target = fan_eye_ + dir * 0.90f;
    if (!words_init_) { words_pos_ = target; words_init_ = true; }
    words_pos_ += (target - words_pos_) * std::min(1.0f, 2.5f * dt);
    if (words_a_ >= 0.01f) draw_sign(sign_words_, words_pos_, words_a_);

    // Directional look arrow at the top of view (above the tutorial plate): points toward the active tutorial target
    // whenever it sits outside the center of gaze (> 18 deg), fading out once the player looks at it (< 14 deg).
    glm::vec3 look_target(0.0f);
    const bool has_target = tutorial_look_target(look_target);
    if (has_target) {
        const glm::vec3 fwd = glm::normalize(last_head_forward_);
        const glm::vec3 right = glm::normalize(last_head_right_);
        const glm::vec3 head_up = glm::normalize(glm::cross(right, fwd));
        const glm::vec3 to_t = look_target - fan_eye_;
        const float t_len = glm::length(to_t);
        if (t_len > 1e-3f) {
            const glm::vec3 dn = to_t / t_len;
            const float dx = glm::dot(dn, right);
            const float dy = glm::dot(dn, head_up);
            const float dz = glm::dot(dn, fwd);
            const float off_deg = glm::degrees(std::acos(std::clamp(dz, -1.0f, 1.0f)));
            if (off_deg > 18.0f) look_arrow_on_ = true;
            else if (off_deg < 14.0f) look_arrow_on_ = false;
            const glm::vec2 want2(dx, dy);
            if (glm::length(want2) > 1e-3f) {
                const glm::vec2 wn = glm::normalize(want2);
                look_arrow_dir_ = settings_.reduced_motion ? wn : glm::normalize(glm::mix(look_arrow_dir_, wn, std::min(1.0f, dt * 12.0f)));
            }
        } else {
            look_arrow_on_ = false;
        }
    } else {
        look_arrow_on_ = false;
    }
    const float agoal = look_arrow_on_ ? 1.0f : 0.0f;
    look_arrow_a_ = settings_.reduced_motion ? agoal
                  : look_arrow_a_ + (agoal - look_arrow_a_) * (1.0f - std::exp(-4.6f * dt / (agoal > look_arrow_a_ ? 0.16f : 0.12f)));
    if (look_arrow_a_ > 0.01f) {
        if (!look_arrow_ready_) init_look_arrow();
        if (look_arrow_ready_ && look_arrow_canvas_.texture_id() != render::kInvalidTexture) {
            const glm::vec3 fwd = glm::normalize(last_head_forward_);
            const glm::vec3 right = glm::normalize(last_head_right_);
            const glm::vec3 head_up = glm::normalize(glm::cross(right, fwd));
            glm::vec3 anchor;
            if (words_a_ > 0.05f) {
                const float ph = sign_words_.plate_h > 0 ? static_cast<float>(sign_words_.plate_h) : static_cast<float>(sign_words_.draw_h) * 0.45f;
                const float plate_h_m = ph * (sign_words_.wcm / 100.0f / static_cast<float>(sign_words_.draw_w));
                const glm::vec3 wn = glm::normalize(fan_eye_ - words_pos_);
                glm::vec3 wu = glm::vec3(0.0f, 1.0f, 0.0f) - wn * wn.y;
                wu = glm::length(wu) > 1e-4f ? glm::normalize(wu) : head_up;
                anchor = words_pos_ + wu * (plate_h_m * 0.5f + 0.046f) + wn * 0.01f;
            } else {
                anchor = fan_eye_ + glm::normalize(fwd + head_up * 0.22f) * 0.85f;
            }
            const glm::vec3 q_n = glm::normalize(fan_eye_ - anchor);
            const glm::vec3 q_u0 = glm::normalize(head_up - q_n * glm::dot(head_up, q_n));
            const glm::vec3 q_r0 = glm::normalize(glm::cross(q_u0, q_n));
            const glm::vec2 d2 = glm::length(look_arrow_dir_) > 1e-3f ? glm::normalize(look_arrow_dir_) : glm::vec2(0.0f, -1.0f);
            WorldQuad q;
            q.normal = q_n;
            q.up = glm::normalize(q_r0 * d2.x + q_u0 * d2.y);
            q.right = glm::normalize(glm::cross(q.up, q.normal));
            const float bob = settings_.reduced_motion ? 0.0f : 0.006f * std::sin(world_sec_ * 5.0f);
            q.center = anchor + q.up * bob;
            q.width = 0.068f;
            q.height = 0.068f;
            render::FxQuadDraw fd;
            fd.model = q.model_matrix();
            fd.main_tex = look_arrow_canvas_.texture_id();
            fd.mode = render::kFxUiQuad;
            fd.color = glm::vec4(1.0f, 1.0f, 1.0f, look_arrow_a_);
            renderer_->submit_fx_quad(fd);
        }
    }
}

// The hand sim's hands: one frame of input per step through handle_input, the right hand picking, the left holding the
// fan. A turned hand is its palm facing away and then toward the eye within 0.7 s (CH:1710-1733).
bool WarlokXrGame::handsim_play_by_hand(const WarlokCore::FAction& act) {
    if (screen_ != XrScreen::Duel || duel_.Current != 0) return false;
    static int logged = 0;
    auto why = [&](const char* w) {
        if (logged++ < 14) WARLOK_LOG_INFO("HandSim by hand: type %d fell back: %s", static_cast<int>(act.Type), w);
        // leave the table as it was: nothing held, the drawer shut and empty
        dragging_card_idx_ = -1;
        dragging_bundle_ = false;
        dragging_piece_id_.clear();
        drawer_open_ = false;
        drawer_slide_ = 0.0f;
        drawer_card_ids_.clear();
        fusion_stack_ready_ = false;
        return false;
    };
    const int acted = duel_action_count_;
    // a fan card's uncovered part: its left, as the next card overlaps its right (CH:1364-1375)
    // a point on the fan card the eye's ray reaches first (the cards overlap): tried round its edges
    auto card_point = [&](int idx) {
        const int n = duel_.Players[0].Hand.Num();
        const WorldQuad q = hand_card_quad(idx, n, 0.0f, false);
        const glm::vec2 offs[] = { { -0.35f, 0.3f }, { 0.35f, 0.3f }, { 0.0f, 0.4f }, { -0.35f, -0.3f }, { 0.35f, -0.3f }, { 0.0f, 0.0f } };
        for (const auto& o : offs) {
            const glm::vec3 p = q.center + q.right * (q.width * o.x) + q.up * (q.height * o.y);
            const glm::vec3 e0(0.0f, 1.25f, 0.75f);
            Ray r{ e0, glm::normalize(p - e0) };
            int best = -1;
            float best_t = 99.0f;
            for (int i = 0; i < n; ++i) {
                float t = 0, u = 0, v = 0;
                if (ray_intersect_quad(r, hand_card_quad(i, n, 0.0f, false), 2.5f, t, u, v) && t < best_t) { best_t = t; best = i; }
            }
            if (best == idx) return p;
        }
        return q.center;
    };
    const glm::vec3 eye(0.0f, 1.25f, 0.75f);
    bool fist = false;   // the move's carry by a fist (grasp) instead of a pinch
    // The hand that acts: cards answer the pick hand; a piece, a switch and the hourglass are taken by either, turn about
    // (PC:3270: both hands, one path). The other hand rests, and gives the free hand's pinch.
    using T = WarlokCore::EActionType;
    const bool either = act.Type == T::End || act.Type == T::Move || act.Type == T::Toggle || act.Type == T::Flip;
    const int hand = either && ((handsim_actions_ / 2) % 2) == 1 ? fan_hand() : pick_hand();
    auto frame = [&](const glm::vec3& tip, bool pressed, bool down, bool released, float facing = 0.0f, bool free_pinch = false) {
        xr::XrFrameInput in;
        in.dt = 1.0f / 72.0f;
        in.head.pos = eye;
        for (int h = 0; h < 2; ++h) {
            in.hands[h].tracked = true;
            in.hands[h].joints_valid = true;
            in.hands[h].palm_pos = in.hands[h].index_tip = in.hands[h].pinch_pos = glm::vec3(h ? 0.3f : -0.3f, 0.6f, 0.6f);
            in.hands[h].aim_origin = eye;
        }
        auto& hs = in.hands[hand];
        hs.index_tip = hs.pinch_pos = hs.palm_pos = tip;
        hs.aim_dir = glm::normalize(tip - eye);
        if (fist) {
            hs.grasp_pressed = pressed;
            hs.grasp_down = down;
            hs.grasp_released = released;
        } else {
            hs.pinch_pressed = pressed;
            hs.pinch_down = down;
            hs.pinch_released = released;
        }
        // the palm's outward normal toward (+1) or away from (-1) the eye
        if (facing != 0.0f) {
            const glm::vec3 n = glm::normalize(eye - tip) * facing;
            hs.palm_rot = glm::quat(glm::vec3(0.0f, -1.0f, 0.0f), n);
        } else {
            hs.palm_rot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        }
        in.hands[1 - hand].pinch_pressed = free_pinch;
        in.hands[1 - hand].pinch_down = free_pinch;
        handle_input(in);
    };
    if (act.Type == T::End) {
        const glm::vec3 hg = hourglass_world();
        frame(hg, true, true, false);
        frame(hg, false, false, true);
        return duel_.Current != 0 ? true : why("the hourglass tap didn't end the turn");
    }
    if (act.Type == T::Summon || act.Type == T::SetTrap) {
        const auto& hand = duel_.Players[0].Hand;
        int idx = -1;
        for (int i = 0; i < hand.Num(); ++i) if (hand[i].Id == act.CardId) idx = i;
        if (idx < 0) return false;
        const int before = hand.Num();
        frame(card_point(idx), false, false, false);
        frame(card_point(idx), true, true, false);
        if (dragging_card_idx_ != idx) return why("the card wasn't picked");
        const glm::vec3 over = card_hold_over_square(act.X, act.Y, 0.06f);   // the card's centre over the square (CH:1947)
        frame(over, false, true, false);
        // the face: turn the hand over when face-down play is enabled and the card starts the other way up; DEF: free hand pinch
        const bool want_down = act.Type == T::SetTrap || (WarlokCore::GAllowFaceDown && act.bFaceDown);
        if (WarlokCore::GAllowFaceDown && place_face_down_ != want_down) {
            frame(over, false, true, false, -1.0f);
            frame(over, false, true, false, 1.0f);
        }
        if (WarlokCore::GAllowFaceDown && want_down && act.Stance == WarlokCore::EStance::Def && !place_def_) frame(over, false, true, false, 0.0f, true);
        frame(over, false, false, true);
        dragging_card_idx_ = -1;
        return (duel_.Players[0].Hand.Num() < before || duel_action_count_ != acted) ? true : why("the card wasn't played");
    }
    if (act.Type == T::Fuse && act.CardIds.Num() >= 2) {
        // The drawer (CH:3546-3773): tap the pull open, carry each card to a bed and let go, tap it shut (the stack rises),
        // pinch the stack and carry it to the square.
        const int before = duel_.Players[0].Hand.Num();
        const glm::vec3 pull = drawer_pull_world();
        frame(pull, true, true, false);
        frame(pull, false, false, true);
        if (!drawer_open_) return why("the drawer didn't open");
        drawer_slide_ = 1.0f;
        drawer_card_ids_.clear();
        const float a = glm::radians(-125.0f);
        const glm::vec2 u(std::cos(a) * side_sign(), std::sin(a));
        for (int k = 0; k < act.CardIds.Num(); ++k) {
            const auto& hand = duel_.Players[0].Hand;
            int idx = -1;
            for (int i = 0; i < hand.Num(); ++i) if (hand[i].Id == act.CardIds[k]) idx = i;
            if (idx < 0) return why("a fusion card isn't in the hand");
            frame(card_point(idx), false, false, false);
            frame(card_point(idx), true, true, false);
            if (dragging_card_idx_ != idx) return why("a fusion card wasn't picked");
            const float rr = 0.55f + 0.36f - 0.056f - (4.0f - k) * 0.055f;
            const glm::vec3 bed = tm_world({ u.x * rr, u.y * rr, 0.654f + 0.03f });
            frame(bed, false, true, false);
            frame(bed, false, false, true);
            dragging_card_idx_ = -1;
        }
        if (static_cast<int>(drawer_card_ids_.size()) != act.CardIds.Num()) return why("the cards weren't staged");
        frame(drawer_pull_world(), true, true, false);
        frame(drawer_pull_world(), false, false, true);
        drawer_slide_ = 0.0f;
        tick_props(1.0f / 72.0f);   // the drawer shuts on the staged cards: the stack
        if (!fusion_stack_ready_) return why("the stack didn't rise");
        const int n = static_cast<int>(drawer_card_ids_.size());
        const glm::vec3 st = fusion_stack_quad(0, n).center;
        frame(st, true, true, false);
        if (!dragging_bundle_) return why("the stack wasn't picked");
        const glm::vec3 over = card_hold_over_square(act.X, act.Y, 0.06f);   // the card's centre over the square (CH:1947)
        frame(over, false, true, false);
        frame(over, false, false, true);
        return (duel_.Players[0].Hand.Num() < before || duel_action_count_ != acted) ? true : why("the fusion wasn't played");
    }
    if (act.Type == T::Spell || act.Type == T::SetSpell) {
        // A spell from the fan: face-up to cast (over any square, or a J onto its monster), face-down to set on a square.
        const auto& hand = duel_.Players[0].Hand;
        int idx = -1;
        for (int i = 0; i < hand.Num(); ++i) if (hand[i].Id == act.CardId) idx = i;
        if (idx < 0) return why("the spell isn't in the hand");
        frame(card_point(idx), false, false, false);
        frame(card_point(idx), true, true, false);
        if (dragging_card_idx_ != idx) return why("the spell wasn't picked");
        int x = act.X, y = act.Y;
        if (act.Type == T::Spell) {
            const auto* tp = act.TargetId.IsEmpty() ? WarlokCore::LeaderOf(duel_, 0) : WarlokCore::FindPiece(duel_, act.TargetId);
            if (!tp) return why("no square to cast over");
            x = tp->X;
            y = tp->Y;
        }
        const glm::vec3 over = card_hold_over_square(x, y, 0.06f);
        frame(over, false, true, false);
        const bool want_down = WarlokCore::GAllowFaceDown && act.Type == T::SetSpell;
        if (WarlokCore::GAllowFaceDown && place_face_down_ != want_down) {
            frame(over, false, true, false, -1.0f);
            frame(over, false, true, false, 1.0f);
        }
        frame(over, false, false, true);
        dragging_card_idx_ = -1;
        return duel_action_count_ != acted ? true : why("the spell wasn't played");
    }
    if (act.Type == T::Toggle) {
        const auto* p = WarlokCore::FindPiece(duel_, act.PieceId);
        if (!p) return why("no piece to switch");
        const glm::vec3 at = board_square_world(p->X, p->Y, 0.0f) + glm::vec3(0.0f, 0.03f, 0.0f);
        frame(at, false, false, false);
        frame(at, true, true, false);
        if (dragging_piece_id_.empty()) return why("the piece wasn't picked");
        frame(at, false, true, false, 0.0f, true);   // the free hand's pinch
        frame(at, false, false, true);
        dragging_piece_id_.clear();
        return duel_action_count_ != acted ? true : why("the piece didn't switch");
    }
    if (act.Type == T::Move) {
        const auto* p = WarlokCore::FindPiece(duel_, act.PieceId);
        if (!p) return false;
        const int fx = p->X, fy = p->Y;
        const glm::vec3 at = board_square_world(fx, fy, 0.0f) + glm::vec3(0.0f, 0.03f, 0.0f);
        fist = (handsim_actions_ % 2) == 1;   // every other move carried by a fist (ControlsHelp's way), the rest by a pinch
        frame(at, false, false, false);
        frame(at, true, true, false);
        if (dragging_piece_id_.empty()) { selected_piece_id_.clear(); return why("the piece wasn't picked"); }
        const glm::vec3 to = board_square_world(act.X, act.Y, 0.0f) + glm::vec3(0.0f, 0.05f, 0.0f);
        frame(to, false, true, false);
        frame(to, false, false, true);
        dragging_piece_id_.clear();
        const auto* q = WarlokCore::FindPiece(duel_, act.PieceId);
        return (!q || q->X != fx || q->Y != fy || duel_action_count_ != acted) ? true : why("the piece didn't move");
    }
    if (act.Type == T::Flip) {
        // Pick the piece up and turn the carrying hand over, the palm away and then to you (PC:3049-3088): a face-down piece
        // flips face-up, a set spell casts. A set J with more than one monster of yours asks which: a pinch at it (PC:2349).
        const auto* p = WarlokCore::FindPiece(duel_, act.PieceId);
        if (!p) return why("no piece to flip");
        const glm::vec3 at = board_square_world(p->X, p->Y, 0.0f) + glm::vec3(0.0f, 0.03f, 0.0f);
        frame(at, false, false, false);
        frame(at, true, true, false);
        if (dragging_piece_id_.empty()) return why("the piece to flip wasn't picked");
        frame(at, false, true, false, -1.0f);
        frame(at, false, true, false, 1.0f);
        frame(at, false, false, true);
        dragging_piece_id_.clear();
        if (!pending_spell_id_.empty()) {
            const auto* tp = act.TargetId.IsEmpty() ? nullptr : WarlokCore::FindPiece(duel_, act.TargetId);
            if (!tp) { pending_spell_id_.clear(); return why("the J asked for a monster the action doesn't name"); }
            const glm::vec3 on = board_square_world(tp->X, tp->Y, 0.0f) + glm::vec3(0.0f, 0.03f, 0.0f);
            frame(on, false, false, false);
            frame(on, true, true, false);
            frame(on, false, false, true);
            pending_spell_id_.clear();
        }
        selected_piece_id_.clear();
        return duel_action_count_ != acted ? true : why("the piece didn't flip");
    }
    return why("not a hand action yet");
}

} // namespace warlok::game
