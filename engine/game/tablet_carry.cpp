// The near tablet as a thing in the room: when it is placed, and how a fist at its gold bar carries it. Unreal's
// AWarlokXRTable::PlaceTablet, UpdateTablet, TryGrabTablet and ReleaseTablet (Source/WarlokChessXR/WarlokXRTable.cpp:696-817)
// and the fist's order in AWarlokXRPlayerController::GrabPressed (WarlokXRPlayerController.cpp:2563-2611).
//
//  - It is placed when it goes from hidden to shown: 38 cm ahead (level) and 20 cm below the eye, facing it, or where the
//    player left it. A page change while it stays shown does not move it.
//  - It is placed again, shown and not held, when something asks (the seat taken or kept after the headset came back, the
//    low-eye height refit, a table placement landing): Unreal's RequestTabletReplace. Unreal sets it there at once; here
//    it glides there in 0.26 s (fast start, soft landing), the house rule for anything that moves while it is looked at.
//  - A fist whose grip is at the bar takes it: within 8 cm of the page's plane, 13.4 cm either side of its middle, from
//    2 cm above the page's foot to 7 cm below it. Either hand, one at a time, and only a hand that took nothing else with
//    that fist (the case's parts and the duel's own picks come first). A controller's grip takes it anywhere at the page
//    (Unreal's lasers branch), since it has no fist to mistake.
//  - Held, it follows the grip rigidly (no smoothing, no turning to the eye), takes no pokes, and drops re-place requests.
//  - Let go (the fist opened, or the tracker lost the hand past its hold), it stays, and that pose is where every later
//    page opens for the session (warlok.XR.TabletReset forgets it). Hidden while held, the grip is dropped and no spot kept.
//  - No sound, buzz or highlight on the bar, as Unreal has none.

#include "game/warlok_xr_game.h"

#include "core/log.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

namespace warlok::game {

namespace {

constexpr float kGlideSec = 0.26f;

float ease_out(float t) { t = std::clamp(t, 0.0f, 1.0f); return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); }

glm::mat4 pose_of(const WorldQuad& q) {
    glm::mat4 m(1.0f);
    m[0] = glm::vec4(q.right, 0.0f);
    m[1] = glm::vec4(q.up, 0.0f);
    m[2] = glm::vec4(q.normal, 0.0f);
    m[3] = glm::vec4(q.center, 1.0f);
    return m;
}

glm::mat4 grip_of(const xr::HandState& h) {
    return glm::translate(glm::mat4(1.0f), h.palm_pos) * glm::mat4_cast(glm::normalize(h.palm_rot));
}

} // namespace

bool WarlokXrGame::tablet_shown() const {
    if (placing()) return false;   // the placement step is up alone (or over a duel, RECENTER VIEW)
    return pause_page_shown() || result_page_shown() || run_page_shown() || (screen_ == XrScreen::PackReveal && !case_ready_);
}

void WarlokXrGame::tablet_reset() {
    tablet_user_ = false;
    if (tablet_hand_ < 0) tablet_placed_ = false;   // back at the eye, if it is up
    WARLOK_LOG_INFO("WARLOK_XRTABLET reset: it opens at the eye again");
}

void WarlokXrGame::update_tablet_place(float dt) {
    const bool asked = !tablet_placed_;
    tablet_placed_ = true;
    const bool shown = tablet_shown();
    if (shown != tablet_shown_) {
        tablet_shown_ = shown;
        if (shown) {
            place_tablet();
            tablet_glide_t_ = 1.0f;   // it opens there
            WARLOK_LOG_INFO("WARLOK_XRTABLET shown at (%.2f, %.2f, %.2f)%s", tablet_at_.x, tablet_at_.y, tablet_at_.z,
                            tablet_user_ ? " (where you left it)" : "");
        } else {
            if (tablet_hand_ >= 0) WARLOK_LOG_INFO("WARLOK_XRTABLET hidden while held: the grip dropped, no spot kept");
            tablet_hand_ = -1;
            tablet_glide_t_ = 1.0f;
        }
    } else if (shown && asked && tablet_hand_ < 0) {
        // A recenter moved the eye, or a placement moved the table under it (TBL:758-765): back in front of the eye, or
        // where the player left it.
        tablet_from_at_ = tablet_at_; tablet_from_normal_ = tablet_normal_; tablet_from_up_ = tablet_up_;
        place_tablet();
        tablet_to_at_ = tablet_at_; tablet_to_normal_ = tablet_normal_; tablet_to_up_ = tablet_up_;
        const bool moved = glm::length(tablet_to_at_ - tablet_from_at_) > 0.001f || glm::dot(tablet_to_normal_, tablet_from_normal_) < 0.9999f;
        if (moved) WARLOK_LOG_INFO("WARLOK_XRTABLET placed again after a recenter at (%.2f, %.2f, %.2f)", tablet_at_.x, tablet_at_.y, tablet_at_.z);
        // The hand sim and the stills do not run in real time: there it is simply there.
        tablet_glide_t_ = (moved && !settings_.reduced_motion && !handsim_mode_ && !page_paints_wait_) ? 0.0f : 1.0f;
    }
    if (tablet_glide_t_ < 1.0f) {
        if (tablet_hand_ >= 0) {
            tablet_glide_t_ = 1.0f;   // a fist took it on the way: it is the hand's now
        } else {
            tablet_glide_t_ = std::min(1.0f, tablet_glide_t_ + dt / kGlideSec);
            const float a = ease_out(tablet_glide_t_);
            tablet_at_ = glm::mix(tablet_from_at_, tablet_to_at_, a);
            const glm::vec3 n = glm::mix(tablet_from_normal_, tablet_to_normal_, a), u = glm::mix(tablet_from_up_, tablet_to_up_, a);
            tablet_normal_ = glm::length(n) > 1e-4f ? glm::normalize(n) : tablet_to_normal_;
            tablet_up_ = glm::length(u) > 1e-4f ? glm::normalize(u) : tablet_to_up_;
        }
    }
}

void WarlokXrGame::update_tablet_carry(const xr::XrFrameInput& input) {
    // What the hands were noted as holding since this ran last (hand_note: a lid card pulled, a part of the case lifted),
    // whichever side of this call in the frame the note was made on.
    int noted[2];
    for (int h = 0; h < 2; ++h) {
        noted[h] = std::max(hand_note_[h], hand_note_prev_[h]);
        hand_note_prev_[h] = hand_note_[h];
        hand_note_[h] = 0;
    }
    const float aspect = 1080.0f / 1920.0f;
    if (tablet_hand_ >= 0) {
        const int h = tablet_hand_;
        const auto& hand = input.hands[h];
        ++tablet_grab_age_;
        if (tablet_grab_age_ <= 2 && noted[h] >= 2) {
            // The same fist took a part of the case, which is asked first (PC:2565-2568): the tablet was never this hand's.
            tablet_hand_ = -1;
            return;
        }
        if (!hand.tracked || !hand.grasp_down) {
            // ReleaseTablet (TBL:806-817): it stays, and here is where it opens from now on. A hand the tracker lost has
            // already been ridden out on its last pose by the hand filter before it reads as gone.
            tablet_hand_ = -1;
            tablet_user_ = true;
            tablet_user_at_ = tablet_at_; tablet_user_normal_ = tablet_normal_; tablet_user_up_ = tablet_up_;
            WARLOK_LOG_INFO("WARLOK_XRTABLET left at (%.2f, %.2f, %.2f) by the %s hand (%s)", tablet_at_.x, tablet_at_.y, tablet_at_.z,
                            h == 0 ? "left" : "right", !hand.tracked ? "the hand was lost" : hand.is_hand_tracking ? "the fist opened" : "the grip let go");
            return;
        }
        if (hand.lost_sec > 0.0f) return;   // out of the tracker's sight, on its last pose: the tablet waits with it
        const glm::mat4 t = grip_of(hand) * tablet_in_grip_;   // TBL:769: rigid, no smoothing, no turning to the eye
        tablet_at_ = glm::vec3(t[3]);
        tablet_normal_ = glm::normalize(glm::vec3(t[2]));
        tablet_up_ = glm::normalize(glm::vec3(t[1]));
        return;
    }
    // The pages that have the tablet's body and bar (render_tablet_body): the pause menu, a lost run's pages, the run's.
    if (!tablet_shown_ || !(pause_page_shown() || result_page_shown() || run_page_shown())) return;
    const WorldQuad q = tablet_quad(aspect);
    for (int h = 0; h < 2; ++h) {
        const auto& hand = input.hands[h];
        if (!hand.tracked || !hand.grasp_pressed || hand.pinch_down || noted[h] >= 2) continue;
        const glm::vec3 rel = hand.palm_pos - q.center;
        const float dn = glm::dot(rel, q.normal), dr = glm::dot(rel, q.right), du = glm::dot(rel, q.up);
        bool on = false;
        if (hand.is_hand_tracking) {
            // Hands-native (TBL:782-788, bBarOnly): only a fist at the gold bar under the page carries it.
            on = std::fabs(dn) < 0.08f && std::fabs(dr) < q.width * 0.2f + 0.05f && du < -(q.height * 0.5f - 0.02f) && du > -(q.height * 0.5f + 0.07f);
        } else {
            // A controller's grip (TBL:790-794): the hand at the page, inside its frame and a margin for the bar.
            on = std::fabs(dn) < 0.08f && std::fabs(dr) < q.width * 0.5f + 0.04f && std::fabs(du) < q.height * 0.5f + 0.06f;
        }
        if (!on) continue;
        tablet_hand_ = h;
        tablet_grab_age_ = 0;
        tablet_glide_t_ = 1.0f;
        tablet_in_grip_ = glm::inverse(grip_of(hand)) * pose_of(q);
        poke_[0].lose();   // a held tablet takes no pokes (PC:2074): a press half made on it ends without a click
        poke_[1].lose();
        WARLOK_LOG_INFO("WARLOK_XRTABLET grabbed by the %s hand's %s, %.1f cm under the page's foot", h == 0 ? "left" : "right",
                        hand.is_hand_tracking ? "fist at the bar" : "grip", (-du - q.height * 0.5f) * 100.0f);
        break;
    }
}

// The play bot, once a run on the first next-table page: opens the pause menu by the MENU plaque, stands in for the headset
// coming back while its page is up (the tablet knocked 30 cm down first, as a page opened at a stale eye is), then carries
// the tablet by its bar, lets it go, and presses RESUME on it where it now is. Every later tablet page of the run (the VS
// splash, the boss's words, the ending) then opens where it was left, and the bot's presses on those prove that too.
bool WarlokXrGame::bot_plan_tablet() {
    if (bot_tablet_stage_ >= 7 || bot_.probe_stage != 0 || handsim_mode_ || !case_ready_) return false;
    if (screen_ != XrScreen::Map) return false;
    if (bot_tablet_stage_ == 0) {
        if (pause_open_ || !bot_shows("duel_pause")) return false;
        bot_tablet_stage_ = 1;
        bot_press("duel_pause");
        return true;
    }
    if (bot_tablet_stage_ == 6 && !pause_open_) { bot_tablet_stage_ = 7; return false; }   // resumed: the run goes on
    if (!pause_open_) return false;
    if (!tablet_shown_ || !bot_shows("pause_resume")) return true;   // its page is still coming
    auto key = [](const glm::vec3& tip, bool grasp, float dur, bool pinch = false) {
        BotKey b; b.tip = tip; b.grasp = grasp; b.pinch = pinch; b.dur = dur; return b;
    };
    auto still = [this](const char* what) {   // a still of the hand as it is now, for the fingertip bead's three looks
        char name[96];
        std::snprintf(name, sizeof(name), "%03d_TABLET_%s.png", ++bot_.shot_n, what);
        bot_.shot = name;
    };
    if (bot_tablet_stage_ == 1) {
        // The headset back on a head: nothing moves while the head settles, then the tablet comes back to the eye.
        bot_tablet_stage_ = 2;
        const glm::vec3 home = tablet_at_;
        exec_command("warlok.XR.HeadsetBack 30");
        const glm::vec3 knocked = tablet_at_;
        auto t0 = std::make_shared<float>(bot_.run_time);
        auto held = std::make_shared<bool>(true);
        bot_begin("the headset back on: the tablet waits for a settled head, then comes back to the eye", {},
                  [this, home, knocked, t0, held]() {
                      if (resume_sim_.waiting) {
                          if (glm::length(tablet_at_ - knocked) > 0.002f) *held = false;   // it moved before the head had settled
                          return false;
                      }
                      if (tablet_glide_t_ < 1.0f || glm::length(tablet_at_ - home) > 0.01f) return false;
                      WARLOK_LOG_INFO("PLAYBOT TABLET back at the eye %.2f s after the headset came back (%s meanwhile)", bot_.run_time - *t0,
                                      *held ? "it kept its place" : "IT MOVED EARLY");
                      return *held;
                  },
                  [this]() { tablet_placed_ = false; }, 5.0f);
        return true;
    }
    if (bot_tablet_stage_ == 2) {
        bot_tablet_stage_ = 3;
        bot_tablet_was_ = tablet_at_;
        const glm::vec3 delta(0.09f, 0.05f, 0.03f);   // to the right, up, and toward the player
        auto bar_now = [this]() {
            const WorldQuad q = tablet_quad(1080.0f / 1920.0f);
            return q.center - q.up * (q.height * 0.5f + 0.017f) + q.normal * 0.003f;
        };
        auto bar0 = std::make_shared<glm::vec3>(0.0f);
        BotStep reach, pinch, carry, leave;
        reach.what = "the tablet's gold bar";
        reach.make = [this, key, bar_now, bar0]() {
            *bar0 = bar_now();
            const glm::vec3 n = tablet_quad(1080.0f / 1920.0f).normal;
            return std::vector<BotKey>{ key(*bar0 + n * 0.07f, false, 0.45f),   // up in front of the bar, the hand open
                                        key(*bar0 + n * 0.07f, false, 0.12f) };
        };
        pinch.what = "a pinch in the air";
        pinch.make = [this, key, still, bar0]() {
            still("bead_idle");                                                 // an open hand at nothing it can press: ivory
            const glm::vec3 at = *bar0 + tablet_quad(1080.0f / 1920.0f).normal * 0.07f;
            return std::vector<BotKey>{ key(at, false, 0.10f), key(at, false, 0.15f, true), key(at, false, 0.15f, true) };
        };
        carry.what = "a fist on the bar";
        carry.make = [this, key, still, bar0, delta]() {
            still("bead_holding");                                              // a pinch held: bright, a third larger
            bot_hands_.fist_palm = true;                                        // carry by the palm so arm rotation doesn't skew delta
            const glm::vec3 at = *bar0 + tablet_quad(1080.0f / 1920.0f).normal * 0.07f;
            return std::vector<BotKey>{ key(at, false, 0.08f, true),
                                        key(at, false, 0.15f),                 // the pinch opens
                                        key(*bar0, false, 0.25f),              // onto the bar, the hand open
                                        key(*bar0, false, 0.15f),
                                        key(*bar0, true, 0.30f),               // the fist closes on it (settled before dragging)
                                        key(*bar0 + delta, true, 0.55f),       // carried
                                        key(*bar0 + delta, true, 0.15f) };
        };
        leave.what = "the fist opens";
        leave.make = [this, key, still, bar0, delta]() {
            still("carried");                                                   // the tablet in the fist, 10 cm from where it opened
            const glm::vec3 n = tablet_quad(1080.0f / 1920.0f).normal;
            return std::vector<BotKey>{ key(*bar0 + delta, true, 0.12f),
                                        key(*bar0 + delta, false, 0.30f),      // let go
                                        key(*bar0 + delta + n * 0.08f, false, 0.30f) };   // and away
        };
        bot_begin("carry the tablet by its gold bar", { reach, pinch, carry, leave },
                  [this, delta]() {
                      if (tablet_hand_ >= 0 || !tablet_user_) return false;
                      const glm::vec3 moved = tablet_at_ - bot_tablet_was_;
                      // With a real 26-joint arm, pitching the wrist ~4 deg while lifting the bar 15 cm below the tablet's
                      // centre swings tablet_at_ by ~1.5 cm along Y/Z (rigid grab at the bar, TBL:769).
                      if (glm::length(moved - delta) > (bot_tracker_ ? 0.03f : 0.015f)) return false;
                      WARLOK_LOG_INFO("PLAYBOT TABLET carried by its bar (%.1f, %.1f, %.1f) cm and left there", moved.x * 100.0f, moved.y * 100.0f,
                                      moved.z * 100.0f);
                      return true;
                  },
                  nullptr, 3.0f);
        return true;
    }
    if (bot_tablet_stage_ == 3) {
        // Taken again, and the tracker loses the hand that carries it: it is let go where it is, and stays.
        bot_tablet_stage_ = 4;
        auto was = std::make_shared<glm::vec3>(tablet_at_);
        BotStep lose;
        lose.what = "the tablet's gold bar again";
        lose.make = [this, key]() {
            bot_hands_.fist_palm = true;
            const WorldQuad q = tablet_quad(1080.0f / 1920.0f);
            const glm::vec3 bar = q.center - q.up * (q.height * 0.5f + 0.017f) + q.normal * 0.003f, to = bar + glm::vec3(-0.03f, -0.02f, 0.0f);
            std::vector<BotKey> k{ key(bar + q.normal * 0.07f, false, 0.35f), key(bar, false, 0.22f), key(bar, true, 0.20f), key(to, true, 0.35f),
                                   key(to, true, 0.60f), key(to, false, 0.25f) };
            k[4].lost = true;   // out of the tracker's sight, the fist still closed
            return k;
        };
        bot_begin("the tracker loses the hand carrying the tablet", { lose },
                  [this, was]() {
                      if (tablet_hand_ >= 0 || !tablet_user_ || glm::length(tablet_at_ - *was) < 0.02f) return false;
                      WARLOK_LOG_INFO("PLAYBOT TABLET let go where the tracker lost the hand, %.1f cm on, and left there", glm::length(tablet_at_ - *was) * 100.0f);
                      return true;
                  },
                  nullptr, 3.0f);
        return true;
    }
    if (bot_tablet_stage_ == 4) {
        // A fingertip held 3.5 cm in front of the page: at something it can press (the bead's gold).
        bot_tablet_stage_ = 5;
        auto at_page = [this]() {
            glm::vec3 p(0.0f), n(0.0f, 0.0f, 1.0f);
            if (!bot_button_world("pause_rules", p, &n)) bot_button_world("pause_resume", p, &n);   // a button low on the page, in view
            return p + n * 0.035f;
        };
        BotStep reach, hold;
        reach.what = "a fingertip in front of the page";
        reach.make = [key, at_page]() { return std::vector<BotKey>{ key(at_page(), false, 0.45f), key(at_page(), false, 0.15f) }; };
        hold.what = "held there";
        hold.make = [key, still, at_page]() { still("bead_near"); return std::vector<BotKey>{ key(at_page(), false, 0.15f) }; };
        bot_begin("a fingertip at the tablet's page", { reach, hold }, []() { return true; }, nullptr, 2.0f);
        return true;
    }
    if (bot_tablet_stage_ == 5) {
        WARLOK_LOG_INFO("PLAYBOT TABLET pressing RESUME on it where it was left, %.1f cm from where it opened",
                        glm::length(tablet_at_ - bot_tablet_was_) * 100.0f);
    }
    bot_tablet_stage_ = 6;
    bot_press("pause_resume");
    return true;
}

} // namespace warlok::game
