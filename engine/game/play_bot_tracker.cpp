// The play bot's hands through a model of PICO's hand tracker ("warlok.PlayBot start tracker", play_bot.cpp's bot_drive).
//
// By default the bot writes the game's HandState directly: perfect positions, instant pinches, no tracker. With "tracker" on
// the command, each of its hands is a real hand's 26-joint skeleton (xr/pico_hand_model.h: a pinch has the thumb's tip on the
// index's, a fist has its fingers curled into the palm), moved and closed at a hand's pace; PICO's tracker is modelled on it
// (its sample rate, latency, tremble, drop-outs, range, one hand covering the other, glitches, its radii); and what the tracker
// reports goes through the same HandTrackerFilter call OpenXrSession::update_hands makes for a bare hand (no grip pose, no
// runtime pinch or grasp, not a controller). The HandState the filter writes is what the game gets. So a run proves the hand
// pipeline the headset feeds, not just the game's logic.
//
// Options on the command: "hz60" (Hand_Tracking_HighFrequency's 60 Hz; 30 by default), "harsh" (PicoTrackerParams::harsh),
// "docwall" (PICO's documented range taken as a wall), "tseed<N>" (the tracker's seed; 42 by default), "wplace" (table
// placement with the bot's written hands; by default the tracker is there too, see bot_tracker_hands).
//
// The log: a line each time the tracker loses a hand and finds it again (PLAYBOT TRACKER), with why, where the hand was (the
// board's row as the player sees it, the fan, the drawer, a page), how far from the eye and whether it held something; each
// thing let go because of it; each pinch or fist the hand meant that the game never got, got twice, or got without one meant;
// each glitch and what it moved. bot_tracker_report() sums it up when the run ends.

#include "game/warlok_xr_game.h"

#include "core/log.h"
#include "xr/pico_hand_model.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

namespace warlok::game {

namespace {

// A hand's pace (ASSUMED: a deliberate pinch closes in about 0.1 s, its tips touch at least 0.05 s, and it opens in 0.12 s; a
// fist closes and opens in 0.15 s and is held at least 0.1 s; once begun, either is finished).
struct GesturePace { float close_sec, open_sec, min_hold_sec; };
constexpr GesturePace kPinchPace{ 0.10f, 0.12f, 0.05f };
constexpr GesturePace kFistPace{ 0.15f, 0.15f, 0.10f };

constexpr float kTileM = 116.0f / 2030.0f;   // a square, in metres (duel_hands.cpp)

float smooth01(float a) { a = std::clamp(a, 0.0f, 1.0f); return a * a * (3.0f - 2.0f * a); }

} // namespace

struct WarlokXrGame::BotTracker {
    BotTracker(const xr::PicoTrackerParams& p, uint64_t seed) : tracker(p, seed) {}

    xr::PicoHandTracker tracker;
    xr::HandTrackerFilter filter[2];
    std::string label;
    double t = 0.0;

    // A gesture closing and opening at a hand's pace.
    struct Gesture {
        enum class S { Open, Closing, Closed, Opening } s = S::Open;
        float amt = 0.0f, held = 0.0f;
        void step(bool want, float dt, const GesturePace& pace) {
            switch (s) {
                case S::Open: if (want) s = S::Closing; break;
                case S::Opening: if (want) s = S::Closing; break;
                default: break;
            }
            if (s == S::Closing) {
                amt += dt / pace.close_sec;
                if (amt >= 1.0f) { amt = 1.0f; s = S::Closed; held = 0.0f; }
            } else if (s == S::Closed) {
                held += dt;
                if (!want && held >= pace.min_hold_sec) s = S::Opening;
            } else if (s == S::Opening) {
                amt -= dt / pace.open_sec;
                if (amt <= 0.0f) { amt = 0.0f; s = S::Open; }
            }
        }
    };
    // Each real hand: where its wrist really is (it never jumps: a jump in where the bot wants it is taken up over ~0.2 s, as
    // an arm would), its turn, its gestures.
    struct Real {
        bool init = false;
        glm::vec3 want_wrist{ 0.0f }, offset{ 0.0f };
        glm::quat rot{ 1.0f, 0.0f, 0.0f, 0.0f };
        Gesture pinch, fist;
        std::array<glm::vec3, xr::kHandJointCount> joints{};
        glm::vec3 prev_tip{ 0.0f };
        bool frozen = false;
        glm::vec3 frozen_at{ 0.0f };
        bool pinch_was_down = false;
    } real[2];

    // --- What happened ---
    struct Region {
        double secs = 0.0, lost_secs = 0.0;
        int starts[5] = {};
        double dist_sum = 0.0, q_sum = 0.0;
        int n = 0;
        float dist_min = 99.0f, dist_max = 0.0f;
        int dropped = 0;
    };
    std::map<std::string, Region> regions;
    struct Episode { bool open = false, window = false, lost = false, let_go = false; double t0 = 0.0, t1 = 0.0; int presses = 0; std::string where; };
    struct GestureCount { int meant = 0, missed = 0, missed_lost = 0, doubled = 0, phantom = 0, repressed = 0; };
    Episode ep[2][2];                // [hand][0 pinch, 1 fist]
    GestureCount count[2];           // [0 pinch, 1 fist]
    bool prev_want[2][2] = {};
    bool was_tracked[2] = {};
    double lost_at[2] = { -1.0, -1.0 };
    std::string lost_where[2];
    xr::PicoLoss lost_cause[2] = { xr::PicoLoss::None, xr::PicoLoss::None };
    bool lost_holding[2] = {};
    xr::JointFilter::State prev_state[2] = { xr::JointFilter::State::None, xr::JointFilter::State::None };
    int rode_out = 0, let_go = 0, let_go_holding = 0;
    bool held_prev[2] = {};
    int dropped_by_loss = 0;
    std::vector<std::string> drop_lines;
    uint64_t last_sample[2] = {};
    struct GlitchWatch { bool on = false; double until = 0.0; float most = 0.0f; bool gesture = false; int kind = 0; std::string where; };
    GlitchWatch gw[2];
    int glitches = 0, glitch_moves_2cm = 0, glitch_gestures = 0;
    float glitch_most = 0.0f;
    double still_sq = 0.0, lag_sum = 0.0;
    int still_n = 0, lag_n = 0;
    double quiet_until[2] = {};
    glm::vec3 prev_shown[2]{};
    int stuck_seen = 0, stuck_lost = 0;
    std::vector<std::string> stuck_lines;
    bool board_logged = false;
    double next_summary = 120.0, next_debug = 0.0;
    bool track_placement = false, placement_noted = false, resume = false;
    float most_offset = 0.0f;           // the real hand catching up a jump of the bot's (cm), the most
    int pinch_while_catching_up = 0;    // frames a pinch closed with the hand still over 3 cm from the bot's aim
};

void WarlokXrGame::bot_tracker_mode(const std::string& cmd) {
    bot_tracker_.reset();
    if (cmd.find("tracker") == std::string::npos) return;
    if (bot_.eye_ray || bot_.controller) {
        WARLOK_LOG_WARN("PLAYBOT TRACKER off: the tracker model is for bare hands, not %s", bot_.controller ? "a controller" : "the eye's ray");
        return;
    }
    xr::PicoTrackerParams p = cmd.find("harsh") != std::string::npos ? xr::PicoTrackerParams::harsh()
                            : cmd.find("docwall") != std::string::npos ? xr::PicoTrackerParams::doc_wall()
                                                                       : xr::PicoTrackerParams{};
    if (cmd.find("hz60") != std::string::npos) p.sample_hz = 60.0f;
    uint64_t seed = 42;
    if (const auto s = cmd.find("tseed"); s != std::string::npos) seed = static_cast<uint64_t>(std::strtoull(cmd.c_str() + s + 5, nullptr, 10));
    bot_tracker_ = std::make_shared<BotTracker>(p, seed);
    bot_tracker_->track_placement = cmd.find("wplace") == std::string::npos;
    bot_tracker_->label = std::string(cmd.find("harsh") != std::string::npos ? "harsh" : cmd.find("docwall") != std::string::npos ? "documented range as a wall" : "default") +
                          ", " + std::to_string(static_cast<int>(p.sample_hz)) + " Hz, seed " + std::to_string(seed);
    WARLOK_LOG_INFO("PLAYBOT TRACKER on (%s): the bot's hands are 26-joint skeletons through a model of PICO's tracker (xr/pico_hand_model.h) "
                    "and the headset's HandTrackerFilter. Samples %.0f Hz, latency %.0f +- %.0f ms, tremble %.1f / %.1f / %.1f mm (joint / tip / "
                    "whole hand) and a %.1f mm wander, drop-outs %.1f a minute up to %.2f s (%.0f %% longer, to %.1f s), range %.0f-%.0f cm (soft "
                    "past the far limit over %.0f cm, nearness over %.0f cm), up %.1f down %.1f left %.1f right %.1f deg (soft over %.0f deg), "
                    "range losses %.2f/s x (1-q)/q, cover %.1f/s x (1-q)/q, reacquire %.2f s, glitches %.1f a minute %.0f-%.0f cm, radii %.0f mm, "
                    "a lost hand's aim %s",
                    bot_tracker_->label.c_str(), p.sample_hz, p.latency_sec * 1000.0f, p.latency_jitter_sec * 1000.0f, p.tremble_joint_m * 1000.0f,
                    p.tremble_tip_m * 1000.0f, p.tremble_whole_m * 1000.0f, p.wander_m * 1000.0f, p.dropout_per_min, p.dropout_max_sec,
                    p.long_dropout_chance * 100.0f, p.long_dropout_max_sec, p.near_m * 100.0f, p.far_m * 100.0f, p.far_band_m * 100.0f,
                    p.near_band_m * 100.0f, p.up_deg, p.down_deg, p.left_deg, p.right_deg, p.angle_band_deg, p.range_loss_hz,
                    p.occlusion_loss_hz, p.reacquire_sec, p.glitch_per_min, p.glitch_min_m * 100.0f, p.glitch_max_m * 100.0f, p.radius_m * 1000.0f,
                    p.stale_aim_when_lost ? "stale at the eye" : "gone");
}

// The bot's two hands this frame, made real and tracked as PICO would, then filtered as the headset filters them.
void WarlokXrGame::bot_tracker_hands(xr::XrFrameInput& in, float dt) {
    BotTracker& T = *bot_tracker_;
    T.t += dt;
    // Table placement goes through the tracker too, unless "wplace" keeps the bot's written hands there. Until 2026-12-05 the
    // tracker's flat palm never read as still (its tremble, over placement's 3.5 cm/s), so the step failed; the game now
    // measures stillness as drift from a resting point (warlok_xr_game.cpp, the one-hand placement) and it locks in about 2 s.
    if (placing() && !T.track_placement) {
        if (!T.placement_noted) {
            T.placement_noted = true;
            WARLOK_LOG_INFO("PLAYBOT TRACKER table placement with the bot's written hands (\"wplace\")");
        }
        T.resume = true;
        return;
    }
    if (T.resume) {
        T.resume = false;
        for (auto& f : T.filter) f.reset();
        for (auto& r : T.real) r.init = false;
    }
    const int act = bot_hands_.hand;
    const glm::vec3 eye = in.head.pos;
    const glm::vec3 right = glm::length(in.head.right) > 0.1f ? glm::normalize(glm::vec3(in.head.right.x, 0.0f, in.head.right.z)) : glm::vec3(1, 0, 0);
    const glm::vec3 fwd = glm::normalize(glm::vec3(in.head.forward.x, 0.0f, in.head.forward.z) + glm::vec3(0.0f, 0.0f, -1e-4f));
    const bool duel = screen_ == XrScreen::Duel;

    // Where a point is, as the player would name it: a row of the board (0 the nearest), the fan, the drawer, the hourglass,
    // a page or the case off the duel.
    const glm::vec3 board_c = board_square_world(3, 3, 0.0f);
    auto where = [&](int h, const glm::vec3& p) -> std::string {
        if (h != act) return "resting";
        if (!duel) return std::string("pages: ") + screen_name();
        const float dz = p.z - board_c.z, dx = p.x - board_c.x;
        if (std::fabs(dx) < 3.9f * kTileM && std::fabs(dz) < 3.9f * kTileM && p.y - board_c.y < 0.30f) {
            const int row = std::clamp(static_cast<int>(std::lround(3.0f - dz / kTileM)), 0, 6);
            return "board row " + std::to_string(row);
        }
        if (glm::length(p - fan_.pivot) < 0.14f) return "fan";
        if (glm::length(p - drawer_pull_world()) < 0.14f) return "drawer";
        if (glm::length(p - hourglass_world()) < 0.12f) return "hourglass";
        return "duel, off the board";
    };
    auto holding = [&](int h) {
        return (card_hand_ == h && (dragging_card_idx_ >= 0 || dragging_bundle_)) || (piece_hand_ == h && !dragging_piece_id_.empty()) ||
               drawer_hand_ == h || hg_hand_ == h || wheel_hand_ == h;
    };
    auto held_name = [&](int h) -> std::string {
        if (card_hand_ == h && dragging_bundle_) return "the stack";
        if (card_hand_ == h && dragging_card_idx_ >= 0) return "a card";
        if (piece_hand_ == h && !dragging_piece_id_.empty()) return "piece " + dragging_piece_id_;
        if (drawer_hand_ == h) return "the drawer";
        if (hg_hand_ == h) return "the hourglass";
        if (wheel_hand_ == h) return "the turntable";
        return "nothing";
    };

    // Once, at the first duel: how far each row of the board is from the eye, against PICO's documented 50 cm.
    if (duel && !T.board_logged) {
        T.board_logged = true;
        const glm::vec3 f = glm::normalize(in.head.forward);
        for (int row = 0; row <= 6; ++row) {
            const glm::vec3 p = board_c + glm::vec3(0.0f, 0.03f, (3.0f - static_cast<float>(row)) * kTileM);
            const glm::vec3 side = p + glm::vec3(3.0f * kTileM, 0.0f, 0.0f);
            WARLOK_LOG_INFO("PLAYBOT TRACKER board row %d (0 nearest): its middle 3 cm over the squares is %.1f cm from the eye (%.1f along the view), "
                            "its outer square %.1f cm; a pinching palm about 8 cm nearer the player",
                            row, glm::length(p - eye) * 100.0f, glm::dot(p - eye, f) * 100.0f, glm::length(side - eye) * 100.0f);
        }
    }

    // A stuck step since the last frame: was the acting hand lost then (a finding about tracking, not the bot)?
    if (bot_.failed > T.stuck_seen) {
        T.stuck_seen = bot_.failed;
        const bool lost_now = !T.tracker.report(act).tracked;
        const double since = T.lost_at[act] >= 0.0 ? T.t - T.lost_at[act] : 1e9;
        const bool lost_lately = lost_now || since < 1.5;
        if (lost_lately) ++T.stuck_lost;
        char b[300];
        std::snprintf(b, sizeof(b), "stuck step %d (%s): hand %s %s", bot_.failed, bot_.fails.empty() ? "?" : bot_.fails.back().c_str(),
                      act == xr::kHandRight ? "R" : "L",
                      lost_now ? ("lost now (" + std::string(xr::pico_loss_name(T.tracker.report(act).cause)) + ")").c_str()
                               : lost_lately ? "lost within the last 1.5 s" : "tracked throughout the last 1.5 s");
        WARLOK_LOG_WARN("PLAYBOT TRACKER %s", b);
        if (T.stuck_lines.size() < 40) T.stuck_lines.push_back(b);
    }

    // 1. The real hands.
    xr::PicoHandTruth truth[2];
    bool want[2][2] = {};
    std::string at[2];
    for (int h = 0; h < 2; ++h) {
        const bool acting = h == act;
        BotTracker::Real& R = T.real[h];
        want[h][0] = acting ? bot_.pinch : bot_.free_pinch;
        want[h][1] = acting && bot_.grasp;
        R.pinch.step(want[h][0], dt, kPinchPace);
        R.fist.step(want[h][1], dt, kFistPace);
        xr::BareHandShape shape;
        shape.pinch = smooth01(R.pinch.amt);
        shape.fist = smooth01(R.fist.amt);
        glm::vec3 target = acting ? bot_.tip : bot_hands_.rest[h];
        // A hand that has taken the drawer's pull or the hourglass to tap it holds still: it doesn't chase what it holds. The
        // bot's tap keys aim at the pull every frame, and with a real pinch's own fingertip motion sliding the drawer under it,
        // that chase fed back on itself (a tap read as a 4.5 cm pull). A move of the bot's own, over 4 cm, is still followed.
        const bool tap_hold = acting && (drawer_hand_ == h || hg_hand_ == h);
        if (tap_hold && !R.frozen) { R.frozen = true; R.frozen_at = target; }
        if (!tap_hold) R.frozen = false;
        if (R.frozen && glm::length(target - R.frozen_at) < 0.04f) target = R.frozen_at;
        const float side = h == xr::kHandRight ? 1.0f : -1.0f;
        const glm::vec3 shoulder = eye + right * (0.18f * side) - glm::vec3(0.0f, 0.22f, 0.0f);
        // Its turn: the fingers out along the arm (from the shoulder to the target) and the palm down; at rest, forward along the
        // table's edge; laying the table, flat and forward; turned to (or from) the eye when the bot turns it.
        glm::vec3 fingers = glm::normalize(target - shoulder + glm::vec3(0.0f, 0.0f, -1e-4f));
        glm::vec3 palm_n(0.0f, -1.0f, 0.0f);
        if (!acting) fingers = glm::normalize(fwd + right * (0.25f * side) - glm::vec3(0.0f, 0.15f, 0.0f));
        else if (placing()) fingers = glm::normalize(fwd - glm::vec3(0.0f, 0.08f, 0.0f));
        glm::quat want_rot;
        if (acting && bot_.facing != 0.0f) {
            palm_n = glm::normalize(eye - target + glm::vec3(0.0f, 1e-4f, 0.0f)) * bot_.facing;
            glm::vec3 f2 = fingers - palm_n * glm::dot(fingers, palm_n);
            if (glm::length(f2) < 1e-3f) f2 = glm::vec3(0.0f, 1.0f, 0.0f) - palm_n * palm_n.y;
            want_rot = xr::bare_hand_rot(glm::normalize(f2), palm_n);
        } else {
            want_rot = xr::bare_hand_rot(fingers, palm_n);
        }
        if (!R.init) R.rot = want_rot;
        R.rot = glm::normalize(glm::slerp(R.rot, want_rot, 1.0f - std::exp(-dt / 0.05f)));
        // The point put on the target: the fingertip; the pinch's middle as the pinch closes; the palm in a fist (play_bot.cpp:
        // "once this intent has made a fist, the palm is the point the bot steers").
        const auto L = xr::bare_hand_local(h, shape);
        glm::vec3 anchor = L[xr::kJointIndexTip];
        anchor = glm::mix(anchor, 0.5f * (L[xr::kJointIndexTip] + L[xr::kJointThumbTip]), shape.pinch);
        // Opening, the hand stays where it pinched and only the fingers move (including through the filter's 80 ms release
        // hold until pinch_down drops): steered by the closed pinch's middle, not drawn 2.5 cm back to the open fingertip
        // before the game receives the let-go.
        if (R.pinch.s == BotTracker::Gesture::S::Opening || (!want[h][0] && R.pinch_was_down)) {
            xr::BareHandShape closed = shape;
            closed.pinch = 1.0f;
            const auto Lc = xr::bare_hand_local(h, closed);
            anchor = 0.5f * (Lc[xr::kJointIndexTip] + Lc[xr::kJointThumbTip]);
        }
        // A pinch after the fist (the turntable's flick: a fist that is refused, then a pinch) puts the pinch on the target again:
        // the bot's written hand had the palm, the fingertip and the pinch all on one point.
        if (acting && bot_hands_.fist_palm && !want[h][0]) anchor = L[xr::kJointPalm];
        const glm::vec3 want_wrist = target - R.rot * anchor;
        // An arm doesn't jump: a jump in where the bot wants the wrist (a hand sent back to rest, the steered point changing to the
        // palm: 8 cm or more in a frame, or faster than 10 m/s) is taken up smoothly. The bot's own moves (at most about 4 m/s)
        // are followed as they are.
        if (!R.init) { R.want_wrist = want_wrist; R.init = true; }
        const float jump = glm::length(want_wrist - R.want_wrist);
        if (jump > std::max(0.08f, 10.0f * dt)) R.offset += R.want_wrist - want_wrist;
        R.want_wrist = want_wrist;
        R.offset *= std::exp(-dt / 0.07f);
        const glm::vec3 wrist = want_wrist + R.offset;
        T.most_offset = std::max(T.most_offset, glm::length(R.offset));
        if (acting && glm::length(R.offset) > 0.03f && R.pinch.s == BotTracker::Gesture::S::Closing) ++T.pinch_while_catching_up;
        for (int j = 0; j < xr::kHandJointCount; ++j) R.joints[j] = wrist + R.rot * L[j];
        truth[h].joints = R.joints;
        truth[h].aim_origin = R.joints[xr::kJointIndexProx];
        truth[h].aim_dir = glm::normalize(R.joints[xr::kJointIndexProx] - shoulder + glm::vec3(0.0f, 0.0f, -1e-4f));
        truth[h].present = !(acting && bot_hands_.lost);
        at[h] = where(h, target);
    }

    // 2. PICO's tracker.
    T.tracker.step(T.t, in.head, truth);
    if (std::getenv("WARLOK_DEBUG_TRACKER") && T.t >= T.next_debug) {
        T.next_debug = T.t + 0.5;
        for (int h = 0; h < 2; ++h) {
            const auto& v = T.tracker.view_now(h);
            const glm::vec3 pm = truth[h].joints[xr::kJointPalm];
            WARLOK_LOG_INFO("PLAYBOT TRACKER debug %s%s on %s: head (%.2f %.2f %.2f) fwd (%.2f %.2f %.2f) right (%.2f %.2f %.2f); target (%.2f %.2f %.2f) "
                            "palm (%.2f %.2f %.2f): %.0f cm, %.0f up, %.0f aside, q %.2f occ %.2f, tracked %d",
                            h == xr::kHandRight ? "R" : "L", h == act ? " (acting)" : "", screen_name(), eye.x, eye.y, eye.z, in.head.forward.x,
                            in.head.forward.y, in.head.forward.z, in.head.right.x, in.head.right.y, in.head.right.z, h == act ? bot_.tip.x : bot_hands_.rest[h].x,
                            h == act ? bot_.tip.y : bot_hands_.rest[h].y, h == act ? bot_.tip.z : bot_hands_.rest[h].z, pm.x, pm.y, pm.z, v.dist * 100.0f,
                            v.up_deg, v.aside_deg, v.q_range, v.q_occ, T.tracker.report(h).tracked ? 1 : 0);
        }
    }

    // 3. The headset's filter, as OpenXrSession::update_hands calls it for a bare hand.
    for (int h = 0; h < 2; ++h) {
        const xr::PicoHandReport& r = T.tracker.report(h);
        xr::HandState& hs = in.hands[h];
        hs = xr::HandState{};
        const glm::vec3 grip = r.tracked ? glm::vec3(0.0f) : r.aim_origin;   // PICO's stale grip sits with its stale aim
        T.filter[h].update(hs, r.tracked, r.tracked, r.joints, r.radii, false, r.aim_valid ? grip : glm::vec3(0.0f),
                           glm::quat(1.0f, 0.0f, 0.0f, 0.0f), 0.0f, 0.0f, r.aim_valid, r.aim_origin, r.aim_dir, dt, h == xr::kHandRight,
                           false, false);
        hs.is_hand_tracking = true;
    }

    // 4. What happened, hand by hand.
    for (int h = 0; h < 2; ++h) {
        const xr::PicoHandReport& r = T.tracker.report(h);
        const xr::PicoView& v = T.tracker.view_now(h);
        const xr::HandState& hs = in.hands[h];
        T.real[h].pinch_was_down = hs.pinch_down;
        bot_hands_.tracked[h] = hs.tracked && hs.lost_sec <= 0.0f;
        const char* hn = h == xr::kHandRight ? "R" : "L";
        auto& reg = T.regions[at[h]];
        reg.secs += dt;
        reg.dist_sum += v.dist;
        reg.q_sum += v.q_range * v.q_occ;
        ++reg.n;
        reg.dist_min = std::min(reg.dist_min, v.dist);
        reg.dist_max = std::max(reg.dist_max, v.dist);
        if (!r.tracked) reg.lost_secs += dt;
        // Lost and found, as the tracker reports it.
        if (T.was_tracked[h] && !r.tracked) {
            T.lost_at[h] = T.t;
            T.lost_where[h] = at[h];
            T.lost_cause[h] = r.cause;
            T.lost_holding[h] = holding(h);
            ++reg.starts[static_cast<int>(r.cause)];
            WARLOK_LOG_INFO("PLAYBOT TRACKER %s lost (%s, %s) at %s: palm %.0f cm from the eye, %.0f deg %s and %.0f deg %s of the view, view %.2f%s%s, "
                            "holding %s, t %.2f s",
                            hn, xr::pico_loss_name(r.cause), r.view.limit, at[h].c_str(), v.dist * 100.0f, std::fabs(v.up_deg),
                            v.up_deg >= 0.0f ? "up" : "down", std::fabs(v.aside_deg), v.aside_deg >= 0.0f ? "right" : "left", v.q_range,
                            v.q_occ < 1.0f ? ", covered by the other hand " : "",
                            v.q_occ < 1.0f ? std::to_string(static_cast<int>((1.0f - v.q_occ) * 100.0f)).append(" %").c_str() : "",
                            held_name(h).c_str(), bot_.run_time);
        } else if (!T.was_tracked[h] && r.tracked && T.lost_at[h] >= 0.0) {
            WARLOK_LOG_INFO("PLAYBOT TRACKER %s back after %.0f ms (%s at %s)", hn, (T.t - T.lost_at[h]) * 1000.0, xr::pico_loss_name(T.lost_cause[h]),
                            T.lost_where[h].c_str());
        }
        if (!r.tracked || r.glitch) T.quiet_until[h] = T.t + 0.3;
        T.was_tracked[h] = r.tracked;
        // The filter: a loss ridden out, or one that let the hand go.
        const auto st = T.filter[h].joints_.state();
        if (T.prev_state[h] == xr::JointFilter::State::Coasting && st == xr::JointFilter::State::Tracked) ++T.rode_out;
        if (T.prev_state[h] == xr::JointFilter::State::Coasting && st == xr::JointFilter::State::None) {
            ++T.let_go;
            if (T.lost_holding[h]) ++T.let_go_holding;
        }
        T.prev_state[h] = st;
        // Something let go while the hand was out of the tracker's sight (the game's own line: INPUT hand N lost).
        const bool held_now = holding(h);
        const bool meant_hold = want[h][0] || want[h][1] || T.real[h].pinch.amt > 0.5f || T.real[h].fist.amt > 0.5f;
        if (T.held_prev[h] && !held_now && meant_hold && (!r.tracked || hs.lost_sec > 0.0f || !hs.tracked)) {
            ++T.dropped_by_loss;
            ++T.regions[T.lost_where[h].empty() ? at[h] : T.lost_where[h]].dropped;
            char b[260];
            std::snprintf(b, sizeof(b), "%s let go of what it held after %.2f s out of the tracker's sight (%s at %s, palm %.0f cm from the eye) on %s",
                          hn, T.lost_at[h] >= 0.0 ? T.t - T.lost_at[h] : 0.0, xr::pico_loss_name(T.lost_cause[h]), T.lost_where[h].c_str(),
                          v.dist * 100.0f, screen_name());
            WARLOK_LOG_WARN("PLAYBOT TRACKER %s", b);
            if (T.drop_lines.size() < 60) T.drop_lines.push_back(b);
        }
        T.held_prev[h] = held_now;
        // The gestures meant against the ones the game got.
        for (int g = 0; g < 2; ++g) {
            auto& e = T.ep[h][g];
            auto& c = T.count[g];
            const bool w = want[h][g];
            const bool pressed = g == 0 ? hs.pinch_pressed : hs.grasp_pressed;
            const char* gname = g == 0 ? "pinch" : "fist";
            auto close_window = [&]() {
                if (!e.window) return;
                e.window = false;
                if (e.presses == 0) {
                    ++c.missed;
                    if (e.lost) ++c.missed_lost;
                    WARLOK_LOG_WARN("PLAYBOT TRACKER %s %s MISSED at %s (meant for %.2f s%s)", hn, gname, e.where.c_str(), e.t1 - e.t0,
                                    e.lost ? ", the tracker lost the hand meanwhile" : ", the hand tracked throughout");
                } else if (e.presses > 1) {
                    if (e.let_go) {
                        c.repressed += e.presses - 1;
                    } else {
                        c.doubled += e.presses - 1;
                        WARLOK_LOG_WARN("PLAYBOT TRACKER %s %s DOUBLED at %s: %d presses for one", hn, gname, e.where.c_str(), e.presses);
                    }
                }
            };
            if (w && !T.prev_want[h][g]) {
                close_window();
                e = BotTracker::Episode{};
                e.open = e.window = true;
                e.t0 = T.t;
                e.where = at[h];
                ++c.meant;
            } else if (!w && T.prev_want[h][g] && e.open) {
                e.open = false;
                e.t1 = T.t;
            }
            if (e.window) {
                if (!r.tracked) e.lost = true;
                if (st == xr::JointFilter::State::None) e.let_go = true;
                if (pressed) ++e.presses;
                if (!e.open && T.t > e.t1 + 0.5) close_window();
            } else if (pressed) {
                ++c.phantom;
                WARLOK_LOG_WARN("PLAYBOT TRACKER %s %s PHANTOM at %s: the game got one the hand didn't make%s", hn, gname, at[h].c_str(),
                                T.gw[h].on ? " (a glitch just before)" : "");
                if (T.gw[h].on) T.gw[h].gesture = true;
            }
            T.prev_want[h][g] = w;
        }
        // A glitch: how far it moved the hand the game sees, and whether it pressed or let go of anything.
        auto& gw = T.gw[h];
        if (r.tracked && r.glitch && r.sample_n != T.last_sample[h]) {
            gw = BotTracker::GlitchWatch{};
            gw.on = true;
            gw.until = T.t + 0.15;
            gw.kind = r.glitch;
            gw.where = at[h];
            ++T.glitches;
        }
        T.last_sample[h] = r.sample_n;
        if (gw.on) {
            if (hs.joints_valid) gw.most = std::max(gw.most, glm::length(hs.index_tip - T.real[h].joints[xr::kJointIndexTip]));
            // A press with the hand open, or a let-go with it closed: the glitch's, not the hand's.
            const auto& R = T.real[h];
            if ((hs.pinch_pressed && R.pinch.amt < 0.3f) || (hs.pinch_released && R.pinch.amt > 0.9f) ||
                (hs.grasp_pressed && R.fist.amt < 0.3f) || (hs.grasp_released && R.fist.amt > 0.9f)) {
                gw.gesture = true;
            }
            if (T.t > gw.until) {
                gw.on = false;
                T.glitch_most = std::max(T.glitch_most, gw.most);
                if (gw.most > 0.02f) ++T.glitch_moves_2cm;
                if (gw.gesture) ++T.glitch_gestures;
                WARLOK_LOG_INFO("PLAYBOT TRACKER %s glitch (%s) at %s: the game's fingertip moved %.1f cm off the hand%s", hn,
                                gw.kind == 1 ? "the whole hand" : "a finger", gw.where.c_str(), gw.most * 100.0f,
                                gw.gesture ? ", and a pinch or fist changed with it" : "");
            }
        }
        // The filtered fingertip against the real one: its wobble on a still hand, its lag on a moving one.
        const glm::vec3 real_tip = T.real[h].joints[xr::kJointIndexTip];
        if (hs.joints_valid && r.tracked && T.t > T.quiet_until[h] && dt > 1e-4f) {
            const float speed = glm::length(real_tip - T.real[h].prev_tip) / dt;
            if (speed < 0.01f) {
                const glm::vec3 d = hs.index_tip - T.prev_shown[h];
                if (glm::length(d) < 0.02f) { T.still_sq += glm::dot(d, d); ++T.still_n; }
            } else if (speed > 0.15f) {
                T.lag_sum += glm::length(hs.index_tip - real_tip);
                ++T.lag_n;
            }
        }
        T.real[h].prev_tip = real_tip;
        T.prev_shown[h] = hs.index_tip;
    }

    if (T.t >= T.next_summary) {
        T.next_summary += 120.0;
        const auto& a = T.tracker.stats(0);
        const auto& b = T.tracker.stats(1);
        WARLOK_LOG_INFO("PLAYBOT TRACKER so far (%.0f s): losses L %d R %d, ridden out %d, let go %d (%d holding), dropped by a loss %d; pinches meant %d, "
                        "missed %d, doubled %d, phantom %d; fists meant %d, missed %d, phantom %d; glitches %d",
                        T.t, a.losses[1] + a.losses[2] + a.losses[3] + a.losses[4], b.losses[1] + b.losses[2] + b.losses[3] + b.losses[4], T.rode_out,
                        T.let_go, T.let_go_holding, T.dropped_by_loss, T.count[0].meant, T.count[0].missed, T.count[0].doubled, T.count[0].phantom,
                        T.count[1].meant, T.count[1].missed, T.count[1].phantom, T.glitches);
    }
}

// The bot's patience with a real hand (bot_drive, at a key's first frame): a key that closes a pinch or a fist, or opens one,
// is read by the game only after the hand has closed or opened most of the way at its pace, the tracker's latency and a sample
// have passed, and (letting go) the filter's own hold (hand_filter.cpp: a pinch is let go after 0.08 s under its threshold, a
// fist after 0.12 s). The bot's keys were timed for a hand written straight into the game; a step that looks right after a
// 0.06 s let-go key saw the card still held.
float WarlokXrGame::bot_tracker_patience(bool key_pinch, bool key_grasp) const {
    if (!bot_tracker_) return 0.0f;
    const auto& p = bot_tracker_->tracker.params();
    // The tracker's delay: its latency at most, and a sample. A key that closes a hand waits that much more (no more: a quick
    // pinch must stay quick, PC:3158-3173 reads one under 0.3 s as a tap); a key that opens one waits for the opening, the
    // delay, the filter's hold and a frame or two besides.
    const float seen = p.latency_sec + p.latency_jitter_sec + 1.0f / std::max(1.0f, p.sample_hz);
    float extra = 0.0f;
    if ((key_pinch && !bot_.pinch) || (key_grasp && !bot_.grasp)) extra = seen;
    if (!key_pinch && bot_.pinch) extra = std::max(extra, 0.6f * kPinchPace.open_sec + seen + 0.08f + 0.03f);
    if (!key_grasp && bot_.grasp) extra = std::max(extra, 0.6f * kFistPace.open_sec + seen + 0.12f + 0.03f);
    return extra;
}

// The run's sum, when it ends (bot_finish): every number the run's report needs.
void WarlokXrGame::bot_tracker_report() {
    if (!bot_tracker_) return;
    BotTracker& T = *bot_tracker_;
    WARLOK_LOG_INFO("PLAYBOT TRACKER REPORT (%s), %.0f s of hands:", T.label.c_str(), T.t);
    for (int h = 0; h < 2; ++h) {
        const auto& s = T.tracker.stats(h);
        WARLOK_LOG_INFO("  %s hand: tracked %.1f %% of %d samples; losses: drop-out %d (%.1f s), range %d (%.1f s), covered %d (%.1f s), out of sight %d "
                        "(%.1f s); lengths < 0.1 s %d, 0.1-0.2 %d, 0.2-0.35 %d, 0.35-0.4 %d, 0.4-1 %d, over 1 s %d, longest %.2f s; glitches %d whole, %d finger",
                        h == 0 ? "L" : "R", s.samples ? 100.0 * s.tracked_samples / s.samples : 0.0, s.samples, s.losses[1], s.lost_sec[1], s.losses[2],
                        s.lost_sec[2], s.losses[3], s.lost_sec[3], s.losses[4], s.lost_sec[4], s.lengths[0], s.lengths[1], s.lengths[2], s.lengths[3],
                        s.lengths[4], s.lengths[5], s.longest_sec, s.glitches_whole, s.glitches_finger);
    }
    WARLOK_LOG_INFO("  the filter: %d losses ridden out, %d let the hand go (%d while it held something); the game let go of %d things while a hand was "
                    "out of the tracker's sight", T.rode_out, T.let_go, T.let_go_holding, T.dropped_by_loss);
    for (const auto& l : T.drop_lines) WARLOK_LOG_INFO("    %s", l.c_str());
    const char* gn[2] = { "pinches", "fists" };
    for (int g = 0; g < 2; ++g) {
        const auto& c = T.count[g];
        WARLOK_LOG_INFO("  %s meant %d: missed %d (%d with the hand lost meanwhile, %d with it tracked), doubled %d, pressed again after a loss let "
                        "go %d, phantom %d", gn[g], c.meant, c.missed, c.missed_lost, c.missed - c.missed_lost, c.doubled, c.repressed, c.phantom);
    }
    WARLOK_LOG_INFO("  glitches %d: %d moved the game's fingertip over 2 cm (the most %.1f cm), %d changed a pinch or fist",
                    T.glitches, T.glitch_moves_2cm, T.glitch_most * 100.0f, T.glitch_gestures);
    // The headset log's jump count (JointFilter::spikes, WARLOK_XR_HANDREACH) against the glitches put in, to check it counts them.
    WARLOK_LOG_INFO("  the headset log's count of one-sample jumps of 3-15 cm: L %d, R %d", T.filter[0].joints_.spikes, T.filter[1].joints_.spikes);
    WARLOK_LOG_INFO("  the filtered fingertip: a still hand's wobble %.2f mm a frame (rms, %d frames); a moving hand's lag %.1f mm (mean, over 15 cm/s, %d frames)",
                    T.still_n ? std::sqrt(T.still_sq / T.still_n) * 1000.0 : 0.0, T.still_n, T.lag_n ? T.lag_sum / T.lag_n * 1000.0 : 0.0, T.lag_n);
    WARLOK_LOG_INFO("  the real hands caught up a jump of the bot's by at most %.1f cm; %d frames of a pinch closing more than 3 cm from the bot's aim",
                    T.most_offset * 100.0f, T.pinch_while_catching_up);
    WARLOK_LOG_INFO("  stuck steps %d, %d of them with the acting hand lost then or within 1.5 s before", T.stuck_seen, T.stuck_lost);
    for (const auto& l : T.stuck_lines) WARLOK_LOG_INFO("    %s", l.c_str());
    WARLOK_LOG_INFO("  where the hands were (palm from the eye; losses started there by drop-out / range / covered / out of sight; time lost; things let go):");
    for (const auto& [name, r] : T.regions) {
        if (r.secs < 0.5) continue;
        WARLOK_LOG_INFO("    %-28s %6.1f s, palm %.0f-%.0f cm (mean %.0f), view %.2f, losses %d / %d / %d / %d, lost %.1f s (%.1f %%), let go %d", name.c_str(),
                        r.secs, r.dist_min * 100.0f, r.dist_max * 100.0f, r.n ? r.dist_sum / r.n * 100.0 : 0.0, r.n ? r.q_sum / r.n : 0.0, r.starts[1],
                        r.starts[2], r.starts[3], r.starts[4], r.lost_secs, r.secs > 0.0 ? 100.0 * r.lost_secs / r.secs : 0.0, r.dropped);
    }
}

} // namespace warlok::game
