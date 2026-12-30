// The briefcase in your hands, and the case's menu flow around it (W2 of docs/XR_RELEASE_GOAL.md).
//
// Unreal's AWarlokXRCaseHands (Source/WarlokChessXR/WarlokXRCaseHands.cpp) with ABriefcaseMenu's liftable parts
// (Source/WarlokChess/BriefcaseMenu.cpp:255-342), and the bits of RunWidgetCase / LidScreenWidget that move around them:
//  - A pinch at a lid card (the cards page, the cashier's offers, a pack's cards turned up) pulls it off the glass: it grows
//    from its slot into your fingers at reading size (11 cm of card), stands over your fingertips turned to your eye with
//    its details beside it, and flies back into its slot when you let go (CardAt :86, TakeCard :188, TickCard :240). Its
//    slot on the glass is dimmed to 0.15 meanwhile (ULidScreenWidget::SetLiftedCard).
//  - A pinch within 5 cm, or a fist within 8 cm, of the deck, the leader, a chip stack or the floor map lifts it: it follows
//    the hand where the hand took it, and eases home when let go (Press :119, TickParts :295, LiftPart / SettleParts). A
//    label over it says what it is (TickLabel :315, PartLabel).
//  - The ticker's notices, DEAL ME IN's 1.7 s, the case's first-time tips, the pack's cards turning up, START on the open
//    menu, the press sounds; and the play bot's once-a-run tries of all of it.
//
// Motion follows the house rule (AGENTS.md): what Unreal sets at once here eases (a fast start, a soft landing), and reduced
// motion sets it at once.

#include "game/warlok_xr_game.h"

#include "core/cvar.h"
#include "core/log.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>

namespace warlok::game {

namespace {

constexpr float kReadWcm = 11.0f;                    // a pulled card at reading size (WarlokXRCase::ReadWcm: 11 cm of card)
constexpr float kPinchCm = 5.0f, kFistCm = 8.0f;     // PinchCm, FistCm: how near a part a pinch or a fist takes it
constexpr float kCardFrontCm = 6.0f, kCardBehindCm = 3.0f;   // a fingertip this far in front of the glass (or behind it) is at a lid card
constexpr float kCardAspect = 1024.0f / 734.0f;      // a W1 card, height over width
// A part let go eases home. Waiting on Justin's word (warlok.Case.PartReturn): 0 (today) = 0.30 s, a fast start and a soft
// landing (AGENTS.md's slide); 1 = Unreal's 0.35 s smoothstep (SettleParts, BriefcaseMenu.cpp:329-342).
int g_part_return = 0;
float part_home_sec() { return g_part_return == 1 ? 0.35f : 0.30f; }
float part_home_ease(float u) {
    u = std::clamp(u, 0.0f, 1.0f);
    if (g_part_return == 1) return u * u * (3.0f - 2.0f * u);   // FMath::SmoothStep(0, 1, u)
    return 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
}
void register_part_return() {
    static bool done = false;
    if (done) return;
    done = true;
    core::CVarRegistry::instance().register_int("warlok.Case.PartReturn", 0,
        "A lifted part of the case let go: 0 = 0.30 s, a fast start and a soft landing (the house rule, today); 1 = Unreal's 0.35 s smoothstep.",
        &g_part_return);
}

// The placement step's plaques pressed by a push. Waiting on Justin's word (warlok.Case.PlacerPushArm): 1 (today) = a fingertip
// 0.2 s clear of every plaque's face is armed and stays armed as it comes in, so a push at any speed presses; 0 = Unreal's
// exact rule (TickPlaques, WarlokXRPlacer.cpp:803, 809): the clear time resets as the fingertip enters the 3 cm in front of a
// face, so only a push that crosses from beyond 3 cm to within 1.2 cm in one frame presses (1.8 cm a frame, about 1.3 m/s at
// 72 Hz); slower, only the pinch does.
int g_placer_push_arm = 1;
void register_placer_push_arm() {
    static bool done = false;
    if (done) return;
    done = true;
    core::CVarRegistry::instance().register_int("warlok.Case.PlacerPushArm", 1,
        "The placement step's plaques: 1 = a fingertip that came from clear of them presses with a push at any speed (today); "
        "0 = Unreal's rule, where only a push of 1.8 cm in one frame does (the pinch always does).",
        &g_placer_push_arm);
}

glm::vec3 tip_of(const xr::HandState& h) { return h.joints_valid ? h.index_tip : h.pinch_pos; }

// HandPose (:66-84): a hand's grip turn, at its fingertip (a pinch) or its grip (a fist).
void hand_pose(const xr::HandState& h, bool grab, glm::vec3& at, glm::quat& rot) {
    rot = glm::length(glm::vec4(h.palm_rot.x, h.palm_rot.y, h.palm_rot.z, h.palm_rot.w)) > 0.5f ? glm::normalize(h.palm_rot) : glm::quat(1, 0, 0, 0);
    at = grab ? h.palm_pos : tip_of(h);
}


// A quantity easing toward a goal over about `tau` seconds (in or out).
void ease_to(float& v, float goal, float dt, float tau_in, float tau_out, bool reduced) {
    if (reduced) { v = goal; return; }
    const float tau = goal > v ? tau_in : tau_out;
    v += (goal - v) * (1.0f - std::exp(-4.6f * dt / std::max(1e-3f, tau)));
    if (std::fabs(v - goal) < 0.004f) v = goal;
}

glm::quat facing_eye(const glm::vec3& at, const glm::vec3& eye) {
    glm::vec3 n = eye - at;
    n = glm::length(n) > 1e-4f ? glm::normalize(n) : glm::vec3(0.0f, 0.0f, 1.0f);
    glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f) - n * n.y;
    up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0.0f, 0.0f, -1.0f);
    const glm::vec3 right = glm::normalize(glm::cross(up, n));
    return glm::normalize(glm::quat_cast(glm::mat3(right, up, n)));
}

WorldQuad quad_of(const glm::vec3& at, const glm::quat& rot, float w, float h) {
    WorldQuad q;
    q.center = at;
    q.right = rot * glm::vec3(1.0f, 0.0f, 0.0f);
    q.up = rot * glm::vec3(0.0f, 1.0f, 0.0f);
    q.normal = rot * glm::vec3(0.0f, 0.0f, 1.0f);
    q.width = w;
    q.height = h;
    return q;
}

bool is_spot_only(const std::string& id) {   // a card's spot that is no press target of its own (Unreal: not an AddHit)
    return id.rfind("deck_inspect_", 0) == 0 || id.rfind("pack_inspect_", 0) == 0 || id.rfind("draft_deck_", 0) == 0;
}

} // namespace

// The case takes hands while it is the title, the map, the cashier or one of their pages (ShowsCase), with nothing over it.
bool WarlokXrGame::case_hands_active() const {
    if (!case_ready_ || pause_open_ || inspect_active_ || placing() || case_deal_t_ >= 0.0f) return false;
    switch (screen_) {
        case XrScreen::Title: return title_case_open_;
        case XrScreen::DeckPick:
        case XrScreen::Draft:
        case XrScreen::Reward:
        case XrScreen::DeckView:
        case XrScreen::Map:
        case XrScreen::Shop:
        case XrScreen::PackReveal:
        case XrScreen::Settings:
        case XrScreen::Credits:
            return true;
        default:
            return false;
    }
}

// CardAt (:86-117): the card under a fingertip at the press layer (from 6 cm in front of it to 3 cm behind), on a page with
// cards (the cards page, the cashier, a pack). Its spot in lid_card_spots_, the last drawn on top; -1 when none.
int WarlokXrGame::lid_card_at(const glm::vec3& tip, bool* on_target) const {
    if (!case_ready_ || !(screen_ == XrScreen::Draft || screen_ == XrScreen::Reward || screen_ == XrScreen::DeckView ||
                          screen_ == XrScreen::Shop || screen_ == XrScreen::PackReveal)) return -1;
    if (lid_typed() < 1.0f || lid_canvas_.hidden()) return -1;
    const WorldQuad q = lid_screen_quad();
    const glm::vec3 rel = tip - q.center;
    const float front = glm::dot(rel, q.normal);
    if (front > kCardFrontCm / 100.0f || front < -kCardBehindCm / 100.0f) return -1;
    const float u = glm::dot(rel, q.right) / q.width + 0.5f, v = 0.5f - glm::dot(rel, q.up) / q.height;
    if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) return -1;
    const int px = static_cast<int>(u * lid_canvas_.width()), py = static_cast<int>(v * lid_canvas_.height());
    for (int i = static_cast<int>(lid_card_spots_.size()) - 1; i >= 0; --i) {
        const ui::Rect& r = lid_card_spots_[static_cast<size_t>(i)].rect;
        if (px < r.x || py < r.y || px >= r.x + r.w || py >= r.y + r.h) continue;
        if (on_target) {
            const std::string hit = lid_canvas_.hit_test(u, v);
            *on_target = !hit.empty() && !is_spot_only(hit);
        }
        return i;
    }
    return -1;
}

// SlotPose (:212-226): the pulled card's slot on the glass, a hair (0.2 cm) in front of the press layer, at its size there.
bool WarlokXrGame::lid_pull_slot(glm::vec3& at, glm::quat& rot, float& wcm) const {
    if (!case_ready_) return false;
    const LidCardSpot* spot = nullptr;
    for (const auto& sp : lid_card_spots_) if (sp.id == lid_pull_.id) spot = &sp;
    if (!spot) return false;
    const WorldQuad q = lid_screen_quad();
    const float cw = static_cast<float>(lid_canvas_.width()), ch = static_cast<float>(lid_canvas_.height());
    const float u = (spot->rect.x + spot->rect.w * 0.5f) / cw - 0.5f, v = (spot->rect.y + spot->rect.h * 0.5f) / ch - 0.5f;
    at = q.center + q.right * (u * q.width) - q.up * (v * q.height) + q.normal * 0.002f;
    rot = glm::normalize(glm::quat_cast(glm::mat3(q.right, q.up, q.normal)));
    wcm = spot->rect.w / cw * q.width * 100.0f;
    return true;
}

void WarlokXrGame::case_hands_let_go_all() {
    // Off the case (a duel, a page over it): the card goes home at once and the parts ease home (TickCase, :389-400).
    if (lid_pull_.out) { lid_pull_.out = false; lid_pull_.hand = -1; lid_pull_.ending = false; lid_dirty_ = true; }
    for (int h = 0; h < 2; ++h) {
        auto& hold = part_hold_[h];
        if (hold.part == kPartNone) continue;
        auto& st = case_parts_[hold.part];
        st.lifted = false;
        st.from = st.cur;
        st.back_t = part_home_sec();
        hold = CasePartHold{};
    }
}

void WarlokXrGame::update_case_hands(const xr::XrFrameInput& input) {
    register_part_return();
    register_placer_push_arm();
    last_pointer_rays_ = input.pointer_rays;
    const float dt = std::clamp(input.dt, 0.0f, 0.05f);
    const bool reduced = settings_.reduced_motion;
    const bool active = case_hands_active();
    pick_tap_cool_ = std::max(0.0f, pick_tap_cool_ - dt);
    if (!active) {
        case_hands_let_go_all();
        pick_tap_down_[0] = pick_tap_down_[1] = false;
    }

    // Draft / Reward hand selection (Playtest 29): touch a card to read it enlarged; tap fingers together (thumb+index
    // pinch, detected even when middle/ring/pinky are curled while pointing!) to select/draft it cleanly.
    const bool pick_page_hands = active && !input.pointer_rays && (screen_ == XrScreen::Draft || screen_ == XrScreen::Reward);
    if (pick_page_hands) {
        const WorldQuad q = lid_screen_quad();
        for (int h = 0; h < 2; ++h) {
            const auto& hand = input.hands[h];
            if (!hand.tracked) { pick_tap_down_[h] = false; continue; }
            const bool tap_now = hand.pinch_down || hand.pinch_strength > 0.76f;
            const bool tap_off = !hand.pinch_down && hand.pinch_strength < 0.44f;
            const bool tap_pressed = (!pick_tap_down_[h] && tap_now) || hand.pinch_pressed;
            if (tap_now) pick_tap_down_[h] = true;
            else if (tap_off) pick_tap_down_[h] = false;
            if (!tap_pressed || pick_tap_cool_ > 0.0f || pick_anim_t_ < 0.85f || lid_typed() < 1.0f || lid_canvas_.hidden()) continue;

            const glm::vec3 tip = tip_of(hand);
            const glm::vec3 rel = tip - q.center;
            const float front = glm::dot(rel, q.normal);
            const float u = glm::dot(rel, q.right) / q.width + 0.5f;
            const float v = 0.5f - glm::dot(rel, q.up) / q.height;
            const bool hand_near_lid = (front <= 0.18f && front >= -0.07f && u >= -0.12f && u <= 1.12f && v >= -0.12f && v <= 1.12f)
                                       || (draft_hover_hand_ == h);
            if (!hand_near_lid) continue;   // a resting hand in your lap never triggers a draft pick

            std::string chosen;
            // 1) Direct card under this hand's fingertip (even up to 16 cm in front of the glass)
            if (u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f && front <= 0.16f && front >= -0.07f) {
                const std::string hit = lid_canvas_.hit_test(u, v);
                if (hit.rfind("pick_card_", 0) == 0) chosen = hit;
            }
            // 2) Currently touched/hovered offer card (covers slight finger drift while pinching)
            if (chosen.empty() && hovered_btn_id_.rfind("pick_card_", 0) == 0) chosen = hovered_btn_id_;
            // 3) Card currently popped up in the reading preview
            if (chosen.empty() && !draft_read_id_.empty() && lid_pv_.a > 0.20f) chosen = draft_read_id_;

            if (!chosen.empty()) {
                pick_tap_cool_ = 0.38f;
                WARLOK_LOG_INFO("WARLOK_XRCASE finger-tap select %s (hand %d, front=%.1f cm, pinch=%.2f)",
                                chosen.c_str(), h, front * 100.0f, hand.pinch_strength);
                handle_ui_button(chosen);
                break;
            }
        }
    } else {
        pick_tap_down_[0] = pick_tap_down_[1] = false;
    }

    for (int h = 0; active && h < 2; ++h) {
        const auto& hand = input.hands[h];
        // Let go: the pinch that pulled the card opened, the gesture that lifted the part opened, or the hand was lost (the
        // hand filter rides a short loss out on its last pose first). Release (:166-184).
        if (lid_pull_.out && lid_pull_.hand == h && (!hand.tracked || !hand.pinch_down)) {
            lid_pull_.hand = -1;   // TickCard flies it back onto the glass
            WARLOK_LOG_INFO("WARLOK_XRCASE card %s let go", lid_pull_.id.c_str());
        }
        auto& hold = part_hold_[h];
        if (hold.part != kPartNone && (!hand.tracked || (hold.grab ? !hand.grasp_down : !hand.pinch_down))) {
            auto& st = case_parts_[hold.part];
            st.lifted = false;
            st.from = st.cur;
            st.back_t = reduced ? 0.0f : part_home_sec();   // it eases home (SettleParts)
            WARLOK_LOG_INFO("WARLOK_XRCASE part %d let go", hold.part);
            hold = CasePartHold{};
        }
        if (!hand.tracked) continue;
        // Press (:119-164): a pinch pulls a lid card, else lifts a part within 5 cm; a fist lifts a part within 8 cm. One thing
        // a hand; a card out already snaps home when another is pulled.
        if (!case_holding(h) && (hand.pinch_pressed || hand.grasp_pressed)) {
            const bool grab = hand.grasp_pressed && !hand.pinch_pressed;
            const glm::vec3 tip = tip_of(hand);
            int spot = -1;
            if (!grab && !input.pointer_rays) {
                spot = lid_card_at(tip, nullptr);
                // On Draft / Reward with hands, pinching an offer card selects it above (don't pull it off the glass);
                // already-drafted bottom-tray cards (draft_deck_*) can still be pinched to inspect.
                if (spot >= 0 && (screen_ == XrScreen::Draft || screen_ == XrScreen::Reward) &&
                    lid_card_spots_[static_cast<size_t>(spot)].id.rfind("pick_card_", 0) == 0) {
                    spot = -1;
                }
            }
            if (input.pointer_rays && hand.pinch_pressed) {
                // The desktop preview's pointer (Unreal's lasers): the card its ray is on, unless the click presses that card
                // (an offer, a burn pick: the page takes it).
                float t = 0.0f, u = 0.0f, v = 0.0f;
                const WorldQuad q = lid_screen_quad();
                if (ray_intersect_quad(Ray{ hand.aim_origin, hand.aim_dir }, q, 3.0f, t, u, v)) {
                    bool on_target = false;
                    const int s = lid_card_at(q.center + q.right * ((u - 0.5f) * q.width) + q.up * ((0.5f - v) * q.height), &on_target);
                    if (s >= 0 && !on_target) spot = s;
                }
            }
            if (spot >= 0) {
                if (lid_pull_.out) { lid_pull_.out = false; lid_pull_.ending = false; }   // one card out at a time
                const LidCardSpot& sp = lid_card_spots_[static_cast<size_t>(spot)];
                lid_pull_.out = true;
                lid_pull_.hand = h;
                lid_pull_.ending = false;
                lid_pull_.id = sp.id;
                lid_pull_.card = sp.card;
                lid_pull_.detail_a = 0.0f;
                if (!lid_pull_slot(lid_pull_.pos, lid_pull_.rot, lid_pull_.wcm)) {
                    lid_pull_.pos = tip;
                    lid_pull_.rot = facing_eye(tip, fan_eye_);
                    lid_pull_.wcm = 4.0f;
                }
                ++lid_pull_.pulls;
                lid_dirty_ = true;   // its slot dims to 0.15
                // Its details, painted off the frame thread into the card details' canvas (no duel is up to want it).
                paint_detail(detail_canvas_, detail_for_card(sp.card, false));
                detail_id_ = "lid:" + sp.id;
                detail_canvas_.hide_until_painted();
                if (handsim_mode_ || page_paints_wait_) detail_canvas_.finish_paint();
                WARLOK_LOG_INFO("WARLOK_XRCASE card %s (%s) pulled off the lid by the %s hand", sp.id.c_str(),
                                ui::fstr_to_utf8(WarlokCore::CardLabel(sp.card)).c_str(), h == 0 ? "left" : "right");
                continue;
            }
            glm::vec3 at;
            glm::quat rot;
            hand_pose(hand, grab, at, rot);
            if (input.pointer_rays) continue;   // a pointer lifts no part (Unreal's lasers: PartOnRay; not on the desktop preview)
            const int part = case_part_near(at, (grab ? kFistCm : kPinchCm) / 100.0f);
            if (part != kPartNone && !case_parts_[part].lifted) {
                const glm::mat4 w = case_part_world(part, case_to_engine(case_part_home_ue(part)));
                const float sc = glm::length(glm::vec3(w[0]));
                auto& st = case_parts_[part];
                st.cur.pos = glm::vec3(w[3]);
                st.cur.rot = glm::normalize(glm::quat_cast(glm::mat3(glm::vec3(w[0]) / sc, glm::vec3(w[1]) / sc, glm::vec3(w[2]) / sc)));
                st.lifted = true;
                st.back_t = 0.0f;
                hold.part = part;
                hold.grab = grab;
                // Kept where the hand took it, in the hand's frame (H.Offset).
                const glm::quat inv = glm::inverse(rot);
                hold.offset.pos = inv * (st.cur.pos - at);
                hold.offset.rot = glm::normalize(inv * st.cur.rot);
                part_last_held_ = h;
                ++part_lifts_;
                WARLOK_LOG_INFO("WARLOK_XRCASE part %d taken by the %s hand (%s)", part, h == 0 ? "left" : "right", grab ? "fist" : "pinch");
            }
        }
    }

    // What each hand is at or holds, for the fingertip bead and the tablet's bar (bNear, IsHolding).
    for (int h = 0; active && h < 2; ++h) {
        const auto& hand = input.hands[h];
        if (!hand.tracked) continue;
        if (case_holding(h)) { hand_note(h, 2); continue; }
        glm::vec3 at;
        glm::quat rot;
        hand_pose(hand, false, at, rot);
        if (lid_card_at(tip_of(hand), nullptr) >= 0 || case_part_near(at, kPinchCm / 100.0f) != kPartNone) hand_note(h, 1);
    }

    // TickParts (:295-313): a held part follows its hand (20 a second); a part let go eases home.
    for (int h = 0; h < 2; ++h) {
        const auto& hold = part_hold_[h];
        if (hold.part == kPartNone) continue;
        const auto& hand = input.hands[h];
        if (!hand.tracked || hand.lost_sec > 0.0f) continue;   // out of the tracker's sight: it waits
        glm::vec3 at;
        glm::quat rot;
        hand_pose(hand, hold.grab, at, rot);
        auto& st = case_parts_[hold.part];
        const glm::vec3 to_pos = at + rot * hold.offset.pos;
        const glm::quat to_rot = glm::normalize(rot * hold.offset.rot);
        const float a = reduced ? 1.0f : 1.0f - std::exp(-20.0f * dt);
        st.cur.pos = glm::mix(st.cur.pos, to_pos, a);
        st.cur.rot = glm::normalize(glm::slerp(st.cur.rot, to_rot, a));
    }
    for (int i = kPartNone + 1; i < kPartCount; ++i) {
        auto& st = case_parts_[i];
        if (st.lifted || st.back_t <= 0.0f) continue;
        st.back_t = std::max(0.0f, st.back_t - dt);
        const glm::mat4 home = case_to_engine(case_part_home_ue(i));
        const float sc = glm::length(glm::vec3(home[0]));
        const glm::quat home_rot = glm::normalize(glm::quat_cast(glm::mat3(glm::vec3(home[0]) / sc, glm::vec3(home[1]) / sc, glm::vec3(home[2]) / sc)));
        const float a = part_home_ease(1.0f - st.back_t / part_home_sec());
        st.cur.pos = glm::mix(st.from.pos, glm::vec3(home[3]), a);
        st.cur.rot = glm::normalize(glm::slerp(st.from.rot, home_rot, a));
        if (st.back_t <= 0.0f) {
            ++part_homes_;
            WARLOK_LOG_INFO("WARLOK_XRCASE part %d home", i);
        }
    }

    // TickCard (:240-293): held, it stands over the fingertips at reading size, turned to the eye; let go, it flies back into
    // its slot (16 a second) and is the page's again once there. Its page changing while it is out ends it.
    if (lid_pull_.out && !lid_pull_.ending) {
        glm::vec3 to_pos;
        glm::quat to_rot;
        float to_w = kReadWcm;
        const bool held = lid_pull_.hand >= 0 && input.hands[lid_pull_.hand].tracked;
        if (held) {
            const auto& hand = input.hands[lid_pull_.hand];
            const glm::vec3 tip = input.pointer_rays ? hand.aim_origin + hand.aim_dir * 0.35f : tip_of(hand);
            const float hcm = to_w * kCardAspect;
            to_pos = tip + glm::vec3(0.0f, (hcm * 0.5f - 1.5f) / 100.0f, 0.0f);
            to_rot = facing_eye(to_pos, fan_eye_);
        } else if (!lid_pull_slot(to_pos, to_rot, to_w)) {
            lid_pull_.out = false;
            lid_pull_.hand = -1;
            lid_dirty_ = true;
            WARLOK_LOG_INFO("WARLOK_XRCASE card %s ended: its page changed while it was out", lid_pull_.id.c_str());
        }
        if (lid_pull_.out) {
            const float a = reduced ? 1.0f : 1.0f - std::exp(-16.0f * dt);
            lid_pull_.pos = glm::mix(lid_pull_.pos, to_pos, a);
            lid_pull_.rot = glm::normalize(glm::slerp(lid_pull_.rot, to_rot, a));
            lid_pull_.wcm = glm::mix(lid_pull_.wcm, to_w, a);
            if (!held && lid_pull_.hand < 0 && glm::length(lid_pull_.pos - to_pos) < 0.003f && std::fabs(lid_pull_.wcm - to_w) < 0.2f) {
                // Back in its slot: the page lights it again, and the card is drawn there until that page is in.
                lid_pull_.pos = to_pos;
                lid_pull_.rot = to_rot;
                lid_pull_.wcm = to_w;
                lid_pull_.ending = true;
                lid_dirty_ = true;
                ++lid_pull_.returns;
                WARLOK_LOG_INFO("WARLOK_XRCASE card %s back in its slot", lid_pull_.id.c_str());
            }
        }
    } else if (lid_pull_.out && lid_pull_.ending && !lid_dirty_ && !lid_canvas_.paint_pending()) {
        lid_pull_.out = false;
    }
    {
        const bool show = lid_pull_.out && !lid_pull_.ending && lid_pull_.hand >= 0 && lid_pull_.wcm > kReadWcm * 0.8f;
        ease_to(lid_pull_.detail_a, show ? 1.0f : 0.0f, dt, 0.16f, 0.12f, reduced);
    }
    // The label over the part held last (TickLabel): in 150 ms, out 120 ms.
    {
        const int h = part_last_held_ >= 0 && part_hold_[part_last_held_].part != kPartNone ? part_last_held_
                    : (part_hold_[0].part != kPartNone ? 0 : (part_hold_[1].part != kPartNone ? 1 : -1));
        if (h >= 0) {
            if (!sign_part_.ready) init_sign(sign_part_, 24.0f, 40, 1000, 150);   // LabelW SetStyle(40, 960), 24 cm wide
            paint_sign(sign_part_, case_part_label(part_hold_[h].part), ui::Color::hex(0xB89848));   // Col::Gold
        }
        ease_to(part_label_a_, h >= 0 ? 1.0f : 0.0f, dt, 0.15f, 0.12f, reduced);
    }
}

void WarlokXrGame::render_case_hands() {
    // The pulled card, and its details beside it once it is in your fingers (on its right as you see it, 1 cm clear).
    if (lid_pull_.out) {
        const float w = lid_pull_.wcm / 100.0f;
        const std::string face_key = ui::CardFaceCache::face_key(lid_pull_.card);
        render::TextureId face_tex = card_faces_.card_back();
        if (!loader_.running() || page_paints_wait_ || handsim_mode_ || card_faces_.has_face(face_key)) {
            face_tex = card_faces_.get_card_face(lid_pull_.card);
        } else {
            loader_.request_card_face(lid_pull_.card, AssetLoader::Pri::Now, false);
        }
        draw_card_3d(quad_of(lid_pull_.pos, lid_pull_.rot, w, w * kCardAspect), face_tex, false);
        if (lid_pull_.detail_a > 0.005f && detail_canvas_.texture_id() != render::kInvalidTexture) {
            const float read_k = settings_.large_text ? 1.2f : 1.0f;   // TEXT SIZE · LARGE: 1.2 times, its edge 1 cm from the card
            const float pw = 0.12f * read_k, ph = pw * static_cast<float>(detail_canvas_.height()) / static_cast<float>(detail_canvas_.width());
            glm::vec3 right = last_head_right_;
            right.y = 0.0f;
            right = glm::length(right) > 1e-4f ? glm::normalize(right) : glm::vec3(1.0f, 0.0f, 0.0f);
            const glm::vec3 at = lid_pull_.pos + right * (w * 0.5f + 0.01f + pw * 0.5f);
            render::FxQuadDraw d;
            d.model = quad_of(at, facing_eye(at, fan_eye_), pw, ph).model_matrix();
            d.main_tex = detail_canvas_.texture_id();
            d.mode = render::kFxUiQuad;
            d.color = glm::vec4(1.0f, 1.0f, 1.0f, lid_pull_.detail_a);
            renderer_->submit_fx_quad(d);
        }
    }
    // The label over a lifted part: over its bounds' top, 4 cm up, turned to the eye.
    if (part_label_a_ > 0.002f) {
        const int h = part_last_held_ >= 0 && part_hold_[part_last_held_].part != kPartNone ? part_last_held_
                    : (part_hold_[0].part != kPartNone ? 0 : (part_hold_[1].part != kPartNone ? 1 : -1));
        static glm::vec3 last_at(0.0f);
        glm::vec3 mn, mx;
        if (h >= 0 && case_part_box(part_hold_[h].part, mn, mx)) last_at = glm::vec3((mn.x + mx.x) * 0.5f, mx.y + 0.04f, (mn.z + mx.z) * 0.5f);
        draw_sign(sign_part_, last_at, part_label_a_);
    }
    // A first-time tip's sign, over the lid's top edge (UpdateTip, WarlokXRDuelControls.cpp:979-991).
    if (lid_tip_a_ > 0.002f) {
        const WorldQuad g = lid_glass_quad();
        float top = -1e9f;
        for (int k = 0; k < 4; ++k) {
            const glm::vec3 c = g.center + g.right * ((k & 1 ? 0.5f : -0.5f) * g.width) + g.up * ((k & 2 ? 0.5f : -0.5f) * g.height);
            top = std::max(top, c.y);
        }
        draw_sign(sign_tip_, glm::vec3(g.center.x, top + 0.065f, g.center.z), lid_tip_a_);
    }
}

// --- The ticker's notices, DEAL ME IN, the tips, the pack, the menu ---------------------------------------------------

void WarlokXrGame::lid_notice(const std::string& text) {
    std::string up = text;
    for (char& ch : up) if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    if (up == lid_notice_) return;
    lid_notice_ = up;
    lid_dirty_ = true;
    WARLOK_LOG_INFO("WARLOK_XRCASE notice: %s", up.c_str());
}

void WarlokXrGame::tick_case_deal(float dt) {
    if (case_deal_t_ < 0.0f) return;
    if (screen_ != XrScreen::Map) { case_deal_t_ = -1.0f; return; }
    case_deal_t_ += dt;
    if (case_deal_t_ < 1.7f) return;
    // StartDuel (RunWidget.cpp:511-520): the table entered, a boss's words first, else the VS splash.
    case_deal_t_ = -1.0f;
    WARLOK_LOG_INFO("WARLOK_XRCASE dealt in: the case shut, the duel 1.7 s after DEAL ME IN");
    WarlokRun::EnterNode(run_);
    if (run_.Phase == WarlokRun::EPhase::Dialogue) {
        dialogue_line_ = 0;
        set_screen(XrScreen::Dialogue);
    } else {
        enter_vs_splash_for_node();
    }
}

// CaseTip (RunWidgetCase.cpp:550-566) as the open case shows its page: THE RUN the first time the next table is up, YOUR CHIPS
// the next time it is, THE CASHIER at the first cashier. Nothing over the menu or the deck pick.
void WarlokXrGame::case_tip() {
    if (!helper_text_on() || !case_ready_) return;
    int t = -1;
    if (screen_ == XrScreen::Map) t = !(settings_.tips_seen & 1) ? 0 : (!(settings_.tips_seen & 2) ? 1 : -1);
    else if (screen_ == XrScreen::Shop) t = !(settings_.tips_seen & 4) ? 2 : -1;
    if (t < 0) return;
    static const char* const kTitle[3] = { "THE RUN", "YOUR CHIPS", "THE CASHIER" };
    std::string body;
    if (t == 0) body = "SIX TABLES STAND BETWEEN YOU AND THE BOSS, AND ONE LOST DUEL ENDS THE RUN. THE DECK YOU PICKED IS YOURS FOR ALL SIX.";
    else if (t == 1) body = "CHIPS ARE YOUR LIFE IN A DUEL AND YOUR MONEY AT THE CASHIER. YOU START WITH " + std::to_string(WarlokCore::GStartLP) +
                            ", AND WHAT YOU WIN CARRIES TO THE NEXT TABLE.";
    else body = "A WIN PAYS YOUR CHIPS LEFT PLUS A BOUNTY. SPEND THEM ON CARDS, SEALED PACKS OR A TALISMAN, BUT YOU DUEL ON WHAT YOU KEEP.";
    // ShowLidTip: no button to press, so it counts as seen once it shows; it goes after 10 s, or when the next one comes.
    settings_.tips_seen |= 1 << t;
    save_store_.save_settings(settings_);
    lid_tip_ = t;
    lid_tip_t_ = 0.0f;
    sign_tip_.wrap_px = 1100 - 40;   // TipLabel = MakeLabel(28, 34, 1100, 300): SetStyle(34, DrawW - 40) (WarlokXRDuelControls.cpp:216-231, 418)
    paint_sign(sign_tip_, std::string("TIP · ") + kTitle[t] + "\n" + body, ui::Color::hex(0xF0D890));   // Col::GoldHi
    WARLOK_LOG_INFO("WARLOK_TIP show %s (lid, over the case)", kTitle[t]);
}

void WarlokXrGame::tick_case_tip(float dt) {
    // Draft first-couple-cards tooltip pop-up (Playtest 29): clearly explains Touch to Read / Tap Fingers Together to
    // Select for the first 3 drafted cards, then gently dismisses once the player has the hang of it.
    const bool want_draft_tip = (screen_ == XrScreen::Draft) && using_hands_ && helper_text_on() && run_.Deck.Num() < 3 &&
                                case_ready_ && case_want_open_ && lid_screen_power() > 0.0f && !pause_open_;
    if (want_draft_tip && !draft_tip_active_) {
        draft_tip_active_ = true;
        lid_tip_ = -1;
        sign_tip_.wrap_px = 1100 - 40;
        paint_sign(sign_tip_, "CARD DRAFT\nTOUCH A CARD TO READ  ·  TAP FINGERS TOGETHER TO SELECT", ui::Color::hex(0xF0D890));
        WARLOK_LOG_INFO("WARLOK_TIP show CARD DRAFT (lid, first cards)");
    } else if (!want_draft_tip && draft_tip_active_) {
        draft_tip_active_ = false;
    }
    if (lid_tip_ >= 0) {
        lid_tip_t_ += dt;
        // TickTips: 10 s; and a duel starting ends it (a lid tip carried into the duel held the duel's first lesson back).
        const bool duel = screen_ == XrScreen::VsSplash || screen_ == XrScreen::Dialogue || screen_ == XrScreen::Duel || screen_ == XrScreen::DuelResult;
        if (lid_tip_t_ > 10.0f || duel || !settings_.tips_enabled) lid_tip_ = -1;
    }
    const bool show = (draft_tip_active_ || lid_tip_ >= 0) && case_ready_ && case_want_open_ && lid_screen_power() > 0.0f && !pause_open_;
    ease_to(lid_tip_a_, show ? 1.0f : 0.0f, dt, 0.15f, 0.12f, settings_.reduced_motion);
}

std::vector<std::string> WarlokXrGame::menu_item_ids() const {
    std::vector<std::string> ids;
    if (save_store_.has_saved_run()) ids.push_back("menu_continue");
    ids.push_back("menu_new");
    ids.push_back("title_settings");
    ids.push_back("app_quit");
    return ids;
}

// TickPack (LidScreenWidget.cpp:3107-3137): the clock runs once the page has typed in; card k turns from 0.35 + 0.6 k s over
// 0.32 s, its face and its two lines showing half way, with a card's tap a little higher each card.
void WarlokXrGame::tick_pack_reveal(float dt) {
    if (screen_ != XrScreen::PackReveal || !case_ready_) { pack_turning_ = -1; return; }
    if (pack_back_canvas_.texture_id() == render::kInvalidTexture) {
        // The case's card back, for a card mid-turn (painted once here: the page has the picture already).
        pack_back_canvas_.init(tex_mgr_, &fonts_, 236, static_cast<uint32_t>(std::lround(236 * kCardAspect)));
        pack_back_canvas_.clear(ui::Color::rgba(0, 0, 0, 0));
        if (const ui::CpuImage* back = fonts_.load_cpu_image("textures/WarlokChess/Menu/Briefcase/T_Brief_CardBack.png")) {
            pack_back_canvas_.draw_image({ 0, 0, static_cast<int>(pack_back_canvas_.width()), static_cast<int>(pack_back_canvas_.height()) }, back, false);
        }
        pack_back_canvas_.commit();
    }
    const int n = last_pack_cards_.Num();
    if (pack_clock_ < 0.0f) {
        if (lid_typed() < 1.0f || lid_canvas_.hidden()) return;
        pack_clock_ = 0.0f;
    } else {
        pack_clock_ += dt;
    }
    int shown = 0, turning = -1;
    for (int k = 0; k < n; ++k) {
        const float u = (pack_clock_ - (0.35f + 0.6f * k)) / 0.32f;
        if (u >= 0.5f) shown = k + 1;
        if (u >= 0.0f && u < 1.0f) turning = k;
    }
    if (settings_.reduced_motion) turning = -1;   // its face at once, no turn
    if (shown > pack_reveal_shown_) {
        for (int k = pack_reveal_shown_; k < shown; ++k) {
            if (audio_) audio_->play_sfx("S_CardPlace", 0.85f, 1.0f + 0.1f * static_cast<float>(k));   // pitch 1 + 0.1 (up - 1)
        }
        pack_reveal_shown_ = shown;
        lid_dirty_ = true;
    }
    if (turning != pack_turning_) { pack_turning_ = turning; lid_dirty_ = true; }
}

// RevealPackNow (LidScreenWidget.cpp:3142-3149): every card up at once, one tap.
void WarlokXrGame::reveal_pack_now() {
    pack_reveal_shown_ = last_pack_cards_.Num();
    pack_clock_ = 1000.0f;
    pack_turning_ = -1;
    if (audio_) audio_->play_sfx("S_CardPlace", 0.85f);
    lid_dirty_ = tablet_dirty_ = true;
}

// The sound a page press makes, as Unreal's handlers play it (RunWidgetCase.cpp, PauseMenuWidgetI.cpp:299): S_UITick for picks,
// tabs, settings taps and BACK; S_UIConfirm for what moves the game on (deal, open, continue, leave the cashier, recenter);
// S_UIBack for the confirm's BACK. Empty: the handler plays its own (a refusal is S_UIBack), or nothing (the placer's plaques).
std::string WarlokXrGame::ui_sound_for(const std::string& id) const {
    // (menu_continue, deck_quick and a deck's picture hand on to the press they stand for, which makes the sound.)
    static const char* const kOwn[] = { "shop_burn_toggle", "shop_burn_confirm", "shop_buy_selected", "shop_reroll", "pack_close", "pack_reveal_all",
                                        "back_to_title", "map_fold", "app_quit", "set_reset", "title_start",
                                        "menu_continue", "deck_quick" };
    for (const char* o : kOwn) if (id == o) return {};
    if (id.rfind("placer_", 0) == 0 || id.rfind("deck_open_", 0) == 0 || id.rfind("pick_card_", 0) == 0 || is_spot_only(id)) return {};
    static const char* const kConfirm[] = { "map_play", "title_resume", "deck_begin", "shop_leave", "pause_recenter", "menu_new_confirm",
                                            "forfeit_confirm", "defeat_retry_deck", "defeat_main_menu", "summary_new_run", "result_continue",
                                            "vs_skip", "dlg_next", "summary_next", "duel_pause", "pause_resume" };
    for (const char* c : kConfirm) if (id == c) return "S_UIConfirm";
    if (id == "menu_cancel") return "S_UIBack";
    return "S_UITick";
}

// --- The placement step's words and plaques (AWarlokXRPlacer: WarlokXRPlacer.cpp:21-28, 133-227, 372-398, 732-949) -----------

void WarlokXrGame::open_placement_over(const char* why) {
    // Unreal's placer is an actor over whatever is up (OpenPlacement, WarlokXRPlayerController.cpp:1987-1999): the case open
    // or shut, the map, the cashier, a duel; while it is up pokes, pinches and fists are its own (PC:2087, 2298, 2565).
    placing_over_ = true;
    open_placement();
    placer_dirty_ = true;
    WARLOK_LOG_INFO("WARLOK_XRPLACE open (%s) over %s", why, screen_name());
}

bool WarlokXrGame::placer_plaque_shown(int k) const {
    // PlaqueSlot (:212-226): CENTER only with warlok.XR.PlaceOneHand 0 (the palm already faces and centres the table); ROOM only
    // where passthrough can work (PC:1047).
    if (k == 1) return false;
    if (k == 2) return last_passthrough_available_;
    return k == 0 || k == 3;
}

bool WarlokXrGame::placer_plaque_world(int k, glm::vec3& at, glm::vec3& normal) const {
    if (!placer_.anchor_valid || !last_seat_valid_ || !placer_plaque_shown(k)) return false;
    int slot = 0, shown = 0;
    for (int i = 0; i < 4; ++i) {
        if (!placer_plaque_shown(i)) continue;
        if (i == k) slot = shown;
        ++shown;
    }
    // Across the row, 13.5 cm apart (PlaqueGapCm), in front of the head where the row's anchor is (tracking space).
    glm::vec3 right = glm::cross(placer_.anchor_fwd, glm::vec3(0.0f, 1.0f, 0.0f));
    right = glm::length(right) > 1e-4f ? glm::normalize(right) : glm::vec3(1.0f, 0.0f, 0.0f);
    at = last_seat_.point(placer_.anchor + right * ((static_cast<float>(slot) - 0.5f * static_cast<float>(shown - 1)) * 0.135f));
    const glm::vec3 eye = last_seat_.point(last_raw_head_pos_);
    normal = glm::length(eye - at) > 1e-4f ? glm::normalize(eye - at) : glm::vec3(0.0f, 0.0f, 1.0f);
    return true;
}

// TickPlaques (:732-817): a fingertip pushed through a plaque's face (under 1.2 cm in front of it, having been clear of every
// face for 0.2 s), or a pinch made within 7 cm of it, presses it as it happens (not on the way back); 0.4 s after opening, a
// hand not making a fist. A controller's trigger is KEEP (SelectPressed while placing, PC:2298-2304).
void WarlokXrGame::tick_placer_plaques(const xr::XrFrameInput& input) {
    register_placer_push_arm();
    auto& pl = placer_;
    if (pl.state != 1) return;
    for (int h = 0; h < 2; ++h) {
        const auto& hs = input.hands[h];
        if (hs.tracked && !hs.is_hand_tracking && hs.pinch_pressed) {
            pl.flash[3] = 1.0f;
            WARLOK_LOG_INFO("WARLOK_XRPLACE KEEP by a controller's trigger");
            handle_ui_button("placer_keep");
            return;
        }
    }
    static const char* const kIds[4] = { "placer_reset", "placer_center", "placer_room", "placer_keep" };
    float hover[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    int pressed = -1;
    const char* how = "";
    for (int h = 0; h < 2; ++h) {
        const auto& hs = input.hands[h];
        const bool live = hs.tracked;
        bool near = false, at_face = false, reach = false;
        const bool can_press = live && hs.grasp_strength < 0.5f;   // FistOff
        const bool pinch = live && hs.pinch_strength >= 0.8f;
        const glm::vec3 tip = tip_of(hs);
        for (int k = 0; k < 4 && live; ++k) {
            glm::vec3 at, n;
            if (!placer_plaque_world(k, at, n)) continue;
            glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f) - n * n.y;
            up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0.0f, 0.0f, -1.0f);
            const glm::vec3 across = glm::normalize(glm::cross(up, n));
            const glm::vec3 d = tip - at;
            const float dist = glm::length(d) * 100.0f, ahead = glm::dot(d, n) * 100.0f;
            const bool over = std::fabs(glm::dot(d, across)) * 100.0f < 0.5f * 11.0f + 1.0f && std::fabs(glm::dot(d, up)) * 100.0f < 0.5f * 4.3f + 1.0f;
            if (dist < 8.0f) { near = true; hover[k] = std::max(hover[k], 1.0f - dist / 8.0f); }
            if (dist < 18.0f) reach = true;   // a hand this near a plaque is reaching for it: it isn't placing
            if (over && ahead < 3.0f && ahead > -5.0f) at_face = true;
            if (!can_press || pressed >= 0 || pl.open_t < 0.4f) continue;
            const bool came_clear = g_placer_push_arm != 0 ? pl.armed[h] : pl.finger_clear[h] > 0.2f;
            if (over && ahead < 1.2f && ahead > -5.0f && came_clear) { pressed = k; how = "a fingertip pushed through it"; }
            else if (pinch && !pl.pinch_was[h] && dist < 7.0f) { pressed = k; how = "a pinch at it"; }
        }
        pl.near_plaque[h] = near;
        pl.reach_plaque[h] = reach;
        pl.pinch_was[h] = pinch;
        // Came from clear of it: 0.2 s clear of every plaque's face arms the fingertip, and it stays armed as it comes in
        // until it presses (or is lost). Unreal resets FingerClear as the fingertip enters the 3 cm in front of a face, before
        // it can reach the 1.2 cm that presses, so there a push counts only if it crosses 1.8 cm in a single frame; the
        // pinch is what presses there. This keeps the rule's words (came from clear of it, then pushed through).
        pl.finger_clear[h] = (live && !at_face) ? pl.finger_clear[h] + input.dt : 0.0f;
        if (pl.finger_clear[h] > 0.2f) pl.armed[h] = true;
        if (!live) pl.armed[h] = false;
    }
    for (int k = 0; k < 4; ++k) ease_to(pl.hover[k], hover[k] > 0.05f ? 1.0f : 0.0f, input.dt, 0.22f, 0.12f, settings_.reduced_motion);
    if (pressed >= 0) {
        pl.finger_clear[0] = pl.finger_clear[1] = 0.0f;
        pl.armed[0] = pl.armed[1] = false;
        pl.flash[pressed] = 1.0f;
        WARLOK_LOG_INFO("WARLOK_XRPLACE %s pressed by %s", kIds[pressed], how);
        handle_ui_button(kIds[pressed]);
    }
}

// The words follow the gaze (PlaceWords, :372-398) and everything fades (Fade: in 220 ms, out 120 ms), after the step closes too.
void WarlokXrGame::tick_placer_visuals(float dt) {
    auto& pl = placer_;
    const bool open = placing() && pl.state != 0;
    const bool reduced = settings_.reduced_motion;
    ease_to(pl.words_a, open ? 1.0f : 0.0f, dt, 0.22f, 0.12f, reduced);
    if (open) {
        const glm::vec3 f = last_head_forward_;
        const float yaw = std::atan2(f.x, -f.z);
        const float pitch = std::clamp(std::asin(std::clamp(f.y, -1.0f, 1.0f)), glm::radians(-12.0f), glm::radians(12.0f));
        const glm::vec3 dir(std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch));
        const glm::vec3 goal = fan_eye_ + dir * 0.55f;
        // While the table moves the room moves round the head, and the words ride with it: no soft follow then.
        if (!pl.words_placed || pl.state == 2 || reduced) { pl.words_at = goal; pl.words_placed = true; }
        else pl.words_at += (goal - pl.words_at) * std::clamp(dt * 2.5f, 0.0f, 1.0f);   // VInterpTo at 2.5
    } else if (pl.words_a <= 0.0f) {
        pl.words_placed = false;
    }
    ease_to(pl.plaque_a, open && (pl.state == 1 || pl.state == 2) && pl.anchor_valid ? 1.0f : 0.0f, dt, 0.22f, 0.12f, reduced);
    for (float& f : pl.flash) ease_to(f, 0.0f, dt, 0.22f, 0.12f, reduced);
}

void WarlokXrGame::render_placer() {
    auto& pl = placer_;
    const float read_k = settings_.large_text ? 1.2f : 1.0f;   // TEXT SIZE · LARGE: the words 1.2 times as large (the plaques keep theirs)
    if (pl.words_a > 0.01f && sign_placer_words_.ready) {
        const float w0 = sign_placer_words_.wcm;
        sign_placer_words_.wcm = w0 * read_k;
        draw_sign(sign_placer_words_, pl.words_at, pl.words_a);
        sign_placer_words_.wcm = w0;
        // The hold's bar 5.2 cm under the words (22 x 0.7 cm), growing from your left as the palm holds still.
        const float fill = pl.state == 1 ? std::clamp(pl.dwell, 0.0f, 1.0f) : 0.0f;
        if (pl.state == 1 && pl.dwell > 0.01f) {
            const glm::vec3 n = glm::normalize(fan_eye_ - pl.words_at + glm::vec3(0.0f, 0.0f, 1e-5f));
            glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f) - n * n.y;
            up = glm::length(up) > 1e-4f ? glm::normalize(up) : glm::vec3(0.0f, 0.0f, -1.0f);
            const glm::vec3 right = glm::normalize(glm::cross(up, n));
            for (int layer = 0; layer < 2; ++layer) {
                const float full = 0.22f, w = layer == 0 ? full : full * fill;
                if (w < 0.0005f) continue;
                WorldQuad b;
                b.normal = n;
                b.up = up;
                b.right = right;
                b.width = w;
                b.height = 0.007f;
                b.center = pl.words_at - up * 0.052f - right * (0.5f * (full - w)) + n * (0.001f + 0.002f * layer);
                render::FxQuadDraw d;
                d.model = b.model_matrix();
                d.main_tex = tex_mgr_->default_white();
                d.mode = render::kFxUiQuad;
                d.color = layer == 0 ? glm::vec4(0.30f, 0.20f, 0.06f, 0.9f * pl.words_a) : glm::vec4(1.0f, 0.66f, 0.16f, pl.words_a);
                renderer_->submit_fx_quad(d);
            }
        }
    }
    // The disc under the placing palm: closes from 13 to 8 cm and brightens as the table locks.
    if (pl.state == 1 && pl.hand >= 0) {
        const float fill = std::clamp(pl.dwell, 0.0f, 1.0f);
        const float dd = glm::mix(0.132f, 0.079f, fill);
        const glm::vec4 gold(1.0f, 0.66f, 0.16f, 1.0f);
        render::DrawItem disc;
        disc.mesh = mesh_mgr_->unit_cylinder();
        disc.model = glm::translate(glm::mat4(1.0f), pl.disc_pos - glm::vec3(0.0f, 0.002f, 0.0f)) * glm::scale(glm::mat4(1.0f), glm::vec3(dd, 0.0015f, dd));
        disc.mode = render::kMatUnlit;
        disc.base_color = glm::vec4(glm::vec3(gold), 0.20f + 0.45f * fill);   // faint, so the glass hand over it still reads
        disc.rim_color = glm::vec3(gold);
        disc.rim_strength = 0.6f;
        disc.transparent = true;
        renderer_->submit_mesh(disc);
    }
    // The plaques: a finger near one grows it 8 % and brightens it, a press dips it 10 %, at 0.55 while the table glides.
    if (pl.plaque_a > 0.01f) {
        for (int k = 0; k < 4; ++k) {
            glm::vec3 at, n;
            if (!sign_plaque_[k].ready || !placer_plaque_world(k, at, n)) continue;
            const float size = 1.0f + 0.08f * pl.hover[k] - 0.10f * pl.flash[k];
            const float w0 = sign_plaque_[k].wcm;
            sign_plaque_[k].wcm = w0 * size;
            draw_sign(sign_plaque_[k], at, pl.plaque_a * (pl.state == 2 ? 0.55f : 0.78f + 0.22f * pl.hover[k]));
            sign_plaque_[k].wcm = w0;
        }
    }
}

// --- The play bot's tries of the case (once a run) ----------------------------------------------------------------------

bool WarlokXrGame::bot_plan_case() {
    if (handsim_mode_ || !case_ready_ || bot_.probe_stage != 0) return false;
    enum : int { kStart = 1, kPullDeck = 2, kPart = 4, kRecenter = 8, kDeal = 16, kBurn = 32, kPullShop = 64, kPackBack = 128, kPullPack = 256, kMenuSlide = 512 };
    auto key = [](const glm::vec3& tip, float dur, bool pinch = false, bool grasp = false) {
        BotKey b; b.tip = tip; b.dur = dur; b.pinch = pinch; b.grasp = grasp; return b;
    };
    auto still = [this](const char* what) {
        char name[96];
        std::snprintf(name, sizeof(name), "%03d_CASE_%s.png", ++bot_.shot_n, what);
        bot_.shot = name;
    };
    // The case open and still, its page typed in and pressable (active_panels' own test), not on its way from the painter.
    const bool settled = case_want_open_ && case_open_t_ >= 1.39f && lid_typed() >= 0.999f && !lid_canvas_.hidden();

    // The menu's light follows the finger (LidScreenWidget.cpp:3232-3240, FWarlokMenuMotion::Select :694-704): a fingertip 3 cm
    // over SETTINGS, then over NEW GAME, never down; the highlight slides there and back (0.14 s each) and NEW GAME stays lit.
    if (!(bot_case_done_ & kMenuSlide) && screen_ == XrScreen::Title && title_case_open_ && settled && !bot_.resume && confirm_action_.empty()) {
        static float wait_from = -1.0f;   // its items still rising in: wait for them (at most 3 s), START after
        if (!menu_built_ || menu_mo_.t <= 0.6f) {
            if (wait_from < 0.0f || elapsed_sec_ < wait_from) wait_from = elapsed_sec_;
            if (elapsed_sec_ - wait_from < 3.0f) return true;
        }
        wait_from = -1.0f;
        bot_case_done_ |= kMenuSlide;
        const auto ids = menu_item_ids();
        int home = 0;
        for (size_t i = 0; i < ids.size(); ++i) if (ids[i] == "menu_new") home = static_cast<int>(i);
        BotStep st;
        st.what = "hover SETTINGS, then NEW GAME, 3 cm off the glass";
        st.make = [this, key]() {
            glm::vec3 s(0.0f), sn(0.0f, 0.0f, 1.0f), g(0.0f), gn(0.0f, 0.0f, 1.0f);
            bot_button_world("title_settings", s, &sn);
            bot_button_world("menu_new", g, &gn);
            return std::vector<BotKey>{ key(s + sn * 0.08f, 0.45f), key(s + sn * 0.03f, 0.3f), key(s + sn * 0.03f, 0.4f),
                                        key(g + gn * 0.03f, 0.3f), key(g + gn * 0.03f, 0.4f), key(g + gn * 0.09f, 0.25f) };
        };
        bot_begin("the menu's light follows the finger", { st },
                  [this, home]() {
                      const auto& m = menu_mo_;
                      const bool done = menu_sel_ == home && m.sel == home && m.hi_from > 0.5f && m.hi_t >= 1.0f;
                      if (done) WARLOK_LOG_INFO("PLAYBOT CASE the menu's highlight slid to SETTINGS under the finger and back to NEW GAME (from item %.2f), never pressed",
                                                m.hi_from);
                      return done;
                  },
                  [this, home]() { menu_sel_ = home; lid_dirty_ = true; }, 3.0f);
        return true;
    }

    // START on the open menu: the lit item (NEW GAME on a first run) is what START does (RunWidgetCase.cpp:410-414).
    if (!(bot_case_done_ & kStart) && screen_ == XrScreen::Title && title_case_open_ && settled && !bot_.resume && confirm_action_.empty()) {
        bot_case_done_ |= kStart;
        const auto ids = menu_item_ids();
        const std::string lit = ids[static_cast<size_t>(std::clamp(menu_sel_, 0, static_cast<int>(ids.size()) - 1))];
        BotStep st;
        st.what = "push START on the open case";
        st.make = [this, key]() {
            const WorldQuad pad = case_start_quad();
            const glm::vec3 at = pad.center, n = pad.normal;
            return std::vector<BotKey>{ key(at + n * 0.06f, 0.45f), key(at + n * 0.06f, 0.25f), key(at - n * 0.006f, 0.22f),
                                        key(at - n * 0.006f, 0.14f), key(at + n * 0.06f, 0.2f) };
        };
        bot_begin("START on the open menu does the lit item (" + lit + ")", { st },
                  [this, lit]() {
                      const bool done = lit == "menu_new" ? (screen_ == XrScreen::Draft || screen_ == XrScreen::DeckPick || confirm_action_ == "menu_new") : screen_ != XrScreen::Title;
                      if (done) WARLOK_LOG_INFO("PLAYBOT CASE START on the open menu did %s: now %s", lit.c_str(), screen_name());
                      return done;
                  },
                  [this, lit]() { handle_ui_button(lit); }, 4.0f);
        return true;
    }

    // A lid card pinched off the glass, held up, and let go: it flies back into its slot.
    auto pull = [&](int bit, int spot_i, const char* what, const char* shot) {
        bot_case_done_ |= bit;
        const std::string id = lid_card_spots_[static_cast<size_t>(spot_i)].id;
        const int pulls0 = lid_pull_.pulls, returns0 = lid_pull_.returns;
        auto spot_at = [this, id]() {
            const WorldQuad q = lid_screen_quad();
            for (const auto& sp : lid_card_spots_) {
                if (sp.id != id) continue;
                const float u = (sp.rect.x + sp.rect.w * 0.5f) / lid_canvas_.width(), v = (sp.rect.y + sp.rect.h * 0.5f) / lid_canvas_.height();
                return q.center + q.right * ((u - 0.5f) * q.width) + q.up * ((0.5f - v) * q.height);
            }
            return q.center;
        };
        auto t0 = std::make_shared<float>(0.0f);
        BotStep reach, take, hold, leave;
        reach.what = std::string("in front of ") + what;
        reach.make = [key, spot_at, this]() {
            const glm::vec3 at = spot_at(), n = lid_screen_quad().normal;
            return std::vector<BotKey>{ key(at + n * 0.07f, 0.45f), key(at + n * 0.025f, 0.30f), key(at + n * 0.025f, 0.10f) };
        };
        take.what = "a pinch on it, drawn up toward the eye";
        take.make = [key, spot_at, this]() {
            const glm::vec3 at = spot_at(), n = lid_screen_quad().normal;
            const glm::vec3 up_to = at + n * 0.20f + glm::vec3(0.0f, 0.04f, 0.0f);
            return std::vector<BotKey>{ key(at + n * 0.025f, 0.15f, true), key(up_to, 0.45f, true), key(up_to, 0.25f, true) };
        };
        hold.what = "held up to read";
        hold.make = [key, spot_at, still, this, shot]() {
            still(shot);
            const glm::vec3 up_to = spot_at() + lid_screen_quad().normal * 0.20f + glm::vec3(0.0f, 0.04f, 0.0f);
            return std::vector<BotKey>{ key(up_to, 0.30f, true) };
        };
        leave.what = "let go";
        leave.make = [key, spot_at, t0, this]() {
            *t0 = bot_.run_time;
            const glm::vec3 up_to = spot_at() + lid_screen_quad().normal * 0.20f + glm::vec3(0.0f, 0.04f, 0.0f);
            return std::vector<BotKey>{ key(up_to, 0.15f), key(up_to + glm::vec3(0.06f, -0.05f, 0.04f), 0.30f) };
        };
        bot_begin(std::string("pull ") + what + " off the lid and let it go", { reach, take, hold, leave },
                  [this, pulls0, returns0, id, t0, what]() {
                      if (lid_pull_.pulls <= pulls0 || lid_pull_.returns <= returns0 || lid_pull_.out) return false;
                      WARLOK_LOG_INFO("PLAYBOT CASE %s (%s) pulled off the lid by a pinch, read, let go, back in its slot %.2f s later", what, id.c_str(),
                                      bot_.run_time - *t0);
                      return true;
                  },
                  nullptr, 4.0f);
    };
    if (!(bot_case_done_ & kPullDeck) && (screen_ == XrScreen::Draft || screen_ == XrScreen::DeckView) && settled &&
        !lid_card_spots_.empty() && !lid_pull_.out) {
        pull(kPullDeck, 0, screen_ == XrScreen::Draft ? "a draft card" : "a deck's card", "card_pulled_deck");
        return true;
    }

    // A part of the case lifted in a fist, carried up, and let go: it eases home.
    if (!(bot_case_done_ & kPart) && screen_ == XrScreen::Map && settled && case_deal_t_ < 0.0f) {
        bot_case_done_ |= kPart;
        glm::vec3 mn, mx;
        if (!case_part_box(kPartDeck, mn, mx)) return false;
        const glm::vec3 c = (mn + mx) * 0.5f;
        const int lifts0 = part_lifts_, homes0 = part_homes_;
        const glm::vec3 carry = c + glm::vec3(0.0f, 0.12f, 0.0f) + glm::normalize(fan_eye_ - c) * 0.05f;
        BotStep reach, lift, leave;
        reach.what = "over the case's deck, the hand open";
        reach.make = [key, c]() { return std::vector<BotKey>{ key(c + glm::vec3(0.0f, 0.10f, 0.0f), 0.45f), key(c + glm::vec3(0.0f, 0.02f, 0.0f), 0.30f) }; };
        lift.what = "a fist on it, lifted";
        lift.make = [key, c, carry]() {
            return std::vector<BotKey>{ key(c + glm::vec3(0.0f, 0.02f, 0.0f), 0.20f, false, true), key(carry, 0.50f, false, true), key(carry, 0.30f, false, true) };
        };
        leave.what = "the fist opens";
        leave.make = [key, carry, still]() {
            still("part_lifted");
            return std::vector<BotKey>{ key(carry, 0.25f, false, true), key(carry, 0.15f), key(carry + glm::vec3(0.0f, 0.06f, 0.05f), 0.30f) };
        };
        bot_begin("lift the case's deck in a fist and let it go", { reach, lift, leave },
                  [this, lifts0, homes0]() {
                      if (part_lifts_ <= lifts0 || part_homes_ <= homes0 || case_parts_[kPartDeck].lifted || case_parts_[kPartDeck].back_t > 0.0f) return false;
                      WARLOK_LOG_INFO("PLAYBOT CASE the deck lifted in a fist, carried 12 cm up, let go, eased home (%s)", case_part_label(kPartDeck).c_str());
                      return true;
                  },
                  nullptr, 3.0f);
        return true;
    }

    // RECENTER VIEW on the lid's SEAT tab: the view recentred and the placement step open (PC:1954-1959, RWC:919-922).
    if (!(bot_case_done_ & kRecenter) && settled) {
        if (screen_ == XrScreen::Map && bot_case_stage_ == 0 && bot_shows("title_settings")) { bot_case_stage_ = 1; bot_press("title_settings"); return true; }
        if (screen_ == XrScreen::Settings && bot_case_stage_ == 1) {
            if (settings_tab_ != 2) { if (bot_shows("set_tab_2")) { bot_press("set_tab_2"); return true; } return false; }
            if (!bot_shows("pause_recenter")) return false;
            bot_case_stage_ = 2;
            bot_case_done_ |= kRecenter;
            bot_press("pause_recenter");
            bot_.expect = [this]() {
                if (!placing()) return false;
                WARLOK_LOG_INFO("PLAYBOT CASE RECENTER VIEW: the view recentred and the placement step open (from %s)", "the lid's SEAT tab");
                return true;
            };
            return true;
        }
    }

    // In the placement step RECENTER VIEW opened: RESET (the game's own seat straight ahead of where you look; PLC:322-329,
    // SolveHeadSeat) and then KEEP (the bot's placement step's own way, below). The desktop preview's recenter resets its camera
    // rather than re-seating as a headset does, so a table KEPT as it stood would be out of the bot's reach for the run.
    if (placing() && bot_case_stage_ == 2 && placer_.state == 1 && bot_shows("placer_reset")) {
        bot_case_stage_ = 3;
        // RESET pushed, and once the table has glided there KEEP pushed, in one go: the hand stays at the row (within 18 cm of
        // a plaque a hand isn't placing), so the bot's flat hand doesn't move the table between the two.
        auto push = [this, key](int k) {
            auto at = [this, k](float in_front, float drop_y) {
                glm::vec3 a, n;
                if (!placer_plaque_world(k, a, n)) return bot_.tip;
                return a + n * in_front + glm::vec3(0.0f, -drop_y, 0.0f);
            };
            // Stay 5 cm in front (palm >= 17 cm from eye, past PICO's 15 cm near limit) and dip 7 cm below the row while traversing laterally so ROOM isn't brushed.
            std::vector<BotKey> keys{ key(at(0.05f, 0.07f), 0.32f), key(at(0.05f, 0.0f), 0.16f), key(at(-0.006f, 0.0f), 0.22f),
                                      key(at(-0.006f, 0.0f), 0.10f), key(at(0.05f, 0.0f), 0.16f), key(at(0.05f, 0.07f), 0.18f) };
            const float in_front[6] = { 0.05f, 0.05f, -0.006f, -0.006f, 0.05f, 0.05f };
            const float drop_y[6] = { 0.07f, 0.0f, 0.0f, 0.0f, 0.0f, 0.07f };
            for (int i = 0; i < 6; ++i) {
                const float d = in_front[i], dy = drop_y[i];
                keys[static_cast<size_t>(i)].track = [at, d, dy]() { return at(d, dy); };
            }
            return keys;
        };
        BotStep reset, keep;
        reset.what = "push RESET";
        reset.make = [push]() { return push(0); };
        keep.what = "push KEEP once the table has glided to the game's seat";
        keep.ready = [this]() { return placer_.state == 1 && settings_.desk_felt_m <= 0.0f; };
        keep.max_wait = 2.0f;
        keep.make = [this, push]() {
            WARLOK_LOG_INFO("PLAYBOT CASE RESET in the placement step: the table glided to the game's seat, the eye %.1f cm from the board's centre",
                            xr::seat_describe(last_seat_, last_raw_head_pos_).eye_to_board * 100.0f);
            return push(3);
        };
        bot_begin("RESET, then KEEP, on the placement step's plaques", { reset, keep },
                  [this]() {
                      if (placer_.state != 3 && placing()) return false;
                      WARLOK_LOG_INFO("PLAYBOT CASE KEEP pushed: the table kept %.1f cm from the eye", xr::seat_describe(last_seat_, last_raw_head_pos_).eye_to_board * 100.0f);
                      return true;
                  },
                  nullptr, 4.0f);
        return true;
    }

    // DEAL ME IN: the case shuts, and the duel deals 1.7 s after the press (RunWidgetCase.cpp:450-491).
    if (!(bot_case_done_ & kDeal) && screen_ == XrScreen::Map && settled && (bot_case_done_ & kRecenter) && bot_shows("map_play")) {
        bot_case_done_ |= kDeal;
        bot_.run_started = true;
        auto t0 = std::make_shared<float>(-1.0f);
        auto shut = std::make_shared<bool>(false);
        BotStep st;
        st.what = "DEAL ME IN";
        st.make = [this, key]() {
            glm::vec3 at, n;
            if (!bot_button_world("map_play", at, &n)) return std::vector<BotKey>{};
            return std::vector<BotKey>{ key(at + n * 0.05f, 0.40f), key(at + n * 0.05f, 0.20f), key(at - n * 0.006f, 0.22f), key(at - n * 0.006f, 0.14f),
                                        key(at + n * 0.05f, 0.22f) };
        };
        bot_begin("DEAL ME IN: the case shuts, the duel deals 1.7 s later", { st },
                  [this, t0, shut]() {
                      if (*t0 < 0.0f) { if (case_deal_t_ < 0.0f && screen_ == XrScreen::Map) return false; *t0 = bot_.run_time - std::max(0.0f, case_deal_t_); }
                      if (screen_ == XrScreen::Map) { if (case_open_t_ <= 0.0f) *shut = true; return false; }
                      const float waited = bot_.run_time - *t0;
                      WARLOK_LOG_INFO("PLAYBOT CASE DEAL ME IN: the case %s, the duel dealt %.2f s after the press (%s)", *shut ? "shut first" : "DID NOT SHUT",
                                      waited, screen_name());
                      return *shut && waited >= 1.6f;
                  },
                  nullptr, 5.0f);
        return true;
    }

    // BURN: refused with S_UIBack when it can't burn (RunWidgetCase.cpp:1016-1035); when it can, a card burned first, and the
    // next BURN at the same cashier is the refusal.
    if (!(bot_case_done_ & kBurn) && screen_ == XrScreen::Shop && settled) {
        if (!burn_mode_ && !WarlokRun::CanBurn(run_)) {
            bot_case_done_ |= kBurn;
            const int ref0 = ui_refusals_;
            bot_press("shop_burn_toggle");
            bot_.expect = [this, ref0]() {
                if (ui_refusals_ <= ref0 || burn_mode_ || screen_ != XrScreen::Shop) return false;
                WARLOK_LOG_INFO("PLAYBOT CASE BURN refused (%s): S_UIBack, the cashier stays", run_.BurnNode == run_.Node ? "one burn a cashier"
                                : run_.Deck.Num() <= WarlokRun::GBurnAbove ? "the deck keeps too few cards" : "not enough chips");
                return true;
            };
            bot_.fallback = nullptr;
            return true;
        }
        if (!burn_mode_ && bot_shows("shop_burn_toggle")) { bot_press("shop_burn_toggle"); return true; }
        if (burn_mode_ && burn_sel_idx_ < 0) {
            // The card nearest the hand that pokes (the page's right column; its far left corner is past a seated arm's reach).
            std::string pick;
            float best = 1e9f;
            for (const auto& b : lid_canvas_.buttons()) {
                glm::vec3 at;
                if (b.id.rfind("shop_burn_sel_", 0) != 0 || !bot_button_world(b.id, at)) continue;
                const float d = glm::length(at - bot_hands_.rest[bot_hands_.hand]);
                if (d < best) { best = d; pick = b.id; }
            }
            for (const auto& b : lid_canvas_.buttons()) {
                if (b.id != pick) continue;
                bot_press(b.id);
                bot_.expect = [this]() { return burn_sel_idx_ >= 0; };   // the pick is red (no page change to see)
                bot_.fallback = nullptr;
                return true;
            }
        }
        if (burn_mode_ && burn_sel_idx_ >= 0 && bot_shows("shop_burn_confirm")) { bot_press("shop_burn_confirm"); return true; }
    }
    if (!(bot_case_done_ & kPullShop) && screen_ == XrScreen::Reward && settled && !lid_card_spots_.empty() && !lid_pull_.out) {
        pull(kPullShop, 0, "a free-pick reward card", "card_pulled_offer");
        return true;
    }
    if (!(bot_case_done_ & kPullShop) && screen_ == XrScreen::Shop && settled && !burn_mode_ && !lid_pull_.out) {
        for (int i = 0; i < static_cast<int>(lid_card_spots_.size()); ++i) {
            if (lid_card_spots_[static_cast<size_t>(i)].id.rfind("shop_sel_card_", 0) == 0) { pull(kPullShop, i, "a cashier's offer", "card_pulled_offer"); return true; }
        }
    }

    // The pack's BACK while its cards are still turning up shows the rest first (RunWidgetCase.cpp:817-823): the fingertip waits
    // in front of it as the page types in and pushes as the first card turns. Then one of its cards is pulled.
    if (!(bot_case_done_ & kPackBack) && screen_ == XrScreen::PackReveal && case_want_open_ && case_open_t_ >= 1.39f &&
        pack_reveal_shown_ < last_pack_cards_.Num()) {
        bot_case_done_ |= kPackBack;
        const int reveals0 = pack_back_reveals_, n = last_pack_cards_.Num();
        auto at = [this]() {   // BACK TO THE CASHIER's middle (BuildPack: 1160, 452, 472 x 128 on the press layer)
            const WorldQuad q = lid_screen_quad();
            const float u = (1160.0f + 236.0f) / lid_canvas_.width(), v = (452.0f + 64.0f) / lid_canvas_.height();
            return q.center + q.right * ((u - 0.5f) * q.width) + q.up * ((0.5f - v) * q.height);
        };
        BotStep wait, push;
        wait.what = "in front of BACK TO THE CASHIER";
        wait.make = [this, key, at]() { const glm::vec3 nrm = lid_screen_quad().normal; return std::vector<BotKey>{ key(at() + nrm * 0.05f, 0.35f) }; };
        push.what = "BACK while the cards turn up";
        push.ready = [this]() { return lid_typed() >= 0.999f && !lid_canvas_.hidden() && pack_clock_ >= 0.0f && bot_shows("pack_close"); };
        push.max_wait = 3.0f;
        push.make = [this, key, at]() {
            const glm::vec3 nrm = lid_screen_quad().normal;
            return std::vector<BotKey>{ key(at() + nrm * 0.05f, 0.05f), key(at() - nrm * 0.006f, 0.16f), key(at() - nrm * 0.006f, 0.08f),
                                        key(at() + nrm * 0.05f, 0.16f) };
        };
        auto logged = std::make_shared<bool>(false);
        bot_begin("the pack's BACK while its cards turn up shows the rest", { wait, push },
                  [this, reveals0, n, logged]() {
                      if (pack_back_reveals_ > reveals0 && screen_ == XrScreen::PackReveal && pack_reveal_shown_ >= n) {
                          WARLOK_LOG_INFO("PLAYBOT CASE the pack's BACK while its cards turned up: the rest turned up at once, the page stayed (%d cards)", n);
                          return true;
                      }
                      if (screen_ != XrScreen::PackReveal && !*logged) {
                          *logged = true;   // its cards were all up before the push landed: it went back, as it should; the next pack tries again
                          bot_case_done_ &= ~kPackBack;
                          WARLOK_LOG_INFO("PLAYBOT CASE the pack's BACK came after its cards were up: back to the cashier (tried again at the next pack)");
                          return true;
                      }
                      return false;
                  },
                  nullptr, 3.0f);
        return true;
    }
    if (screen_ == XrScreen::PackReveal && settled) {
        const int n = last_pack_cards_.Num();
        if (!(bot_case_done_ & kPullPack) && pack_reveal_shown_ >= n && pack_turning_ < 0 && !lid_card_spots_.empty() && !lid_pull_.out) {
            pull(kPullPack, 0, "a pack's card", "card_pulled_pack");
            return true;
        }
    }
    return false;
}

} // namespace warlok::game
