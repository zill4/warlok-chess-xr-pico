#pragma once

// A model of PICO's hand tracker, for the desktop play bot (game/play_bot_tracker.cpp, "warlok.PlayBot start tracker") and
// its tests (xr/pico_hand_model_test.cpp). Given the real hands and the head, it gives what PICO's OpenXR runtime reports
// for each bare hand this frame: XR_EXT_hand_tracking's 26 joints and their radii, whether the hand is tracked at all, and
// the aim pose. The bot's hands then go through the same HandTrackerFilter as the headset's (OpenXrSession::update_hands),
// so a desktop run plays through the hand pipeline PICO feeds instead of around it. The PICO emulator gives no hand joints.
//
// What it models, each a field of PicoTrackerParams with PICO's or Heavenly Hollow's (HH) number as the default, marked
// ASSUMED where neither gives one:
//  - the cameras' sample rate (the same joints repeat between samples) and the latency to the app;
//  - joint tremble and a slow wander of the whole hand;
//  - short drop-outs, a few frames long, now and then a longer one;
//  - PICO's documented range (distance and angles from the headset) with a soft edge: past each limit the view gets worse
//    (more tremble, more losses) until the hand is lost for good;
//  - one hand covering the other from the headset's view; the hand near the face;
//  - the odd single-sample glitch (the whole joint set, or one finger, jumping a few cm);
//  - PICO's radii (15 mm on every joint), and the aim pose it keeps reporting near the eye for a hand it has lost.
// Deterministic from a seed: the same inputs give the same reports.

#include "xr/hand_filter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>

namespace warlok::xr {

struct PicoTrackerParams {
    // --- Sampling ---------------------------------------------------------------------------------------------------------
    // PICO tracks hands at 60 Hz with Hand_Tracking_HighFrequency in the manifest ("High-frequency tracking (60Hz)", PICO SDK
    // 6.2 unity-pico-xr_interaction-pack_hand-tracking_use-hand-tracking.md); the default rate isn't stated: 30 Hz ASSUMED.
    // Between samples the runtime gives the same joints again.
    float sample_hz = 30.0f;
    // From the cameras to the joints the app reads: "a frame or two" at the display's 72 to 90 Hz. ASSUMED (PICO publishes no
    // figure): 21 ms (1.5 frames at 72 Hz), give or take 5 ms.
    float latency_sec = 0.021f;
    float latency_jitter_sec = 0.005f;

    // --- Tremble (per-axis standard deviation of each sample's noise) -----------------------------------------------------
    // HH hand_filter.h:26 ("a still hand with 1.5-2.5 mm of tremble", measured on PICO with --script handtest) and its fault
    // model, HH hand_test.cpp:10-13, 293-303: 1.5 mm at the knuckles, 2.5 mm at the fingertips and the joints next to them,
    // 1 mm of the whole hand, and a slow 1 mm wander with a 0.5 s time constant.
    float tremble_joint_m = 0.0015f;
    float tremble_tip_m = 0.0025f;
    float tremble_whole_m = 0.0010f;
    float wander_m = 0.0010f;
    float wander_tau_sec = 0.5f;

    // --- Drop-outs ----------------------------------------------------------------------------------------------------------
    // HH hand_filter.h:3: "Hand tracking drops out for a few frames at a time (on PICO about 18 short losses in 3 minutes of
    // play)": 6 a minute, each a Poisson event, in view or not. "Short" is under HH's 0.4 s grace, which held through them
    // (HH's handtest puts in 10-400 ms, hand_test.cpp:304). Lengths from one sample to dropout_max_sec, skewed short
    // (length = one sample x (max / one sample)^(u^skew), u uniform: with skew 2 the median is about 2 samples at 30 Hz,
    // "a few frames"). ASSUMED: 1 in 20 is a longer one, up to 1.5 s.
    float dropout_per_min = 6.0f;
    float dropout_max_sec = 0.40f;
    float dropout_len_skew = 2.0f;
    float long_dropout_chance = 0.05f;
    float long_dropout_max_sec = 1.5f;

    // --- Range (PICO SDK 6.2 unity-pico-xr_interaction-pack_hand-tracking_ergonomics-&-device-limitations.md) ---------------
    // "Depth 152mm~500mm. If the hands are too far from the device or too close to the body, the device can not recognize hand
    // poses"; 57.5 deg up, 72.5 down, 61.5 left, 60.5 right. Measured here from the eye to the palm's centre: the distance,
    // and the angles up and aside of the head's forward axis.
    float near_m = 0.152f, far_m = 0.500f;
    float up_deg = 57.5f, down_deg = 72.5f, left_deg = 61.5f, right_deg = 60.5f;
    // The soft edge (ASSUMED shape and width). The view quality q (1 well in view .. 0 not at all) is the product of one factor
    // a limit: each far limit's factor falls by a smoothstep from the limit to `band` past it (the documented value is where
    // the view starts to get worse, not a wall); nearness falls from near_m + near_band_m (the hand nearing the face) to 0 at
    // near_m. While tracked the hand is lost at range_loss_hz x (1 - q) / q a second (so q = 0 is certain), and the joints
    // tremble range_tremble_gain x (1 - q) more. The width and rate are set against the only measurements there are:
    // Heavenly Hollow's ~18 losses in 3 minutes were over a sandbox about 70 cm from the eye (HH hand_test.cpp: eye 55 cm
    // back and 45 cm over it), and playtest 27's headset trace (Saved/headset_logs/2026-12-05_pico_hands) had both hands
    // tracked 26 of 26 joints with the fingertip up to 54 cm from the eye. So past 50 cm PICO degrades slowly, not at once:
    // q is 0.6 at 70 cm and 0 at 95 cm (a seated arm's full reach), and adds about 0.05 losses a second at 70 cm.
    // doc_wall() below takes the documented range at its word instead.
    float far_band_m = 0.45f;
    float near_band_m = 0.08f;
    float angle_band_deg = 10.0f;
    float range_loss_hz = 0.07f;
    float range_tremble_gain = 2.0f;

    // --- One hand over the other (PICO, same page: "avoiding dual-hand or single-hand obstructions") -----------------------
    // ASSUMED: a hand is a disc of hand_radius_m round its palm; the nearer hand covers the farther by the discs' overlap as
    // the eye sees them, q_occ = 1 - overlap, lost at occlusion_loss_hz x (1 - q_occ) / q_occ a second.
    float hand_radius_m = 0.06f;
    float occlusion_loss_hz = 2.0f;
    float occlusion_tremble_gain = 2.0f;

    // ASSUMED: a hand lost to range or cover is found again no sooner than this, and then on a sample with probability q.
    float reacquire_sec = 0.15f;

    // --- Glitches -----------------------------------------------------------------------------------------------------------
    // ASSUMED rate: playtest 27's trace logged no frame jumping over 15 cm in 65 s ("bad frames 0"); smaller jumps aren't
    // logged anywhere. One sample with the whole joint set, or one finger's joints, moved glitch_min_m to glitch_max_m.
    float glitch_per_min = 3.0f;
    float glitch_min_m = 0.02f, glitch_max_m = 0.08f;
    float finger_glitch_share = 0.5f;

    // --- What else the runtime reports --------------------------------------------------------------------------------------
    // PICO's radii: 15 mm on every joint (docs/PLAYTESTS.md, playtest 27: "PICO's radii (15 mm on every joint: fingers 3 cm
    // thick)"; hand_filter.cpp's note on the bare hand; HH hand_test.cpp:16-17).
    float radius_m = 0.015f;
    // A hand whose joints are gone still has a live aim (and grip) pose near the eye: playtest 27's trace, "runtime active 0,
    // joints valid 0/26, controller 0, aim 1 grip 1, ... wrist (3, 3, 5) cm right/up/ahead of the eye".
    bool stale_aim_when_lost = true;

    // HH's own stress faults (hand_test.cpp:304: a drop-out every 1.2 to 3 s, 10-400 ms) and everything else worse: half
    // again the tremble, 2.5 display frames of latency, a long drop-out in 10, a glitch every 5 s up to 15 cm, a narrower
    // range edge (lost for good 25 cm past 50 cm) and a slower reacquire.
    static PicoTrackerParams harsh() {
        PicoTrackerParams p;
        p.latency_sec = 0.035f;
        p.latency_jitter_sec = 0.010f;
        p.tremble_joint_m *= 1.5f;
        p.tremble_tip_m *= 1.5f;
        p.tremble_whole_m *= 1.5f;
        p.wander_m *= 1.5f;
        p.dropout_per_min = 28.0f;
        p.long_dropout_chance = 0.10f;
        p.glitch_per_min = 12.0f;
        p.glitch_max_m = 0.15f;
        p.far_band_m = 0.25f;
        p.range_loss_hz = 0.5f;
        p.occlusion_loss_hz = 4.0f;
        p.reacquire_sec = 0.25f;
        return p;
    }
    // PICO's documented range at its word: the far limit is the middle of a 10 cm edge (lost for good at 55 cm) and an angle
    // limit the middle of a 6 deg one; everything else the default.
    static PicoTrackerParams doc_wall() {
        PicoTrackerParams p;
        p.far_m = 0.45f;
        p.far_band_m = 0.10f;
        p.up_deg -= 3.0f;
        p.down_deg -= 3.0f;
        p.left_deg -= 3.0f;
        p.right_deg -= 3.0f;
        p.angle_band_deg = 6.0f;
        p.range_loss_hz = 2.0f;
        return p;
    }
};

// The real hand this frame, as the cameras would see it (world space, the game's metres).
struct PicoHandTruth {
    std::array<glm::vec3, kHandJointCount> joints{};
    glm::vec3 aim_origin{ 0.0f };
    glm::vec3 aim_dir{ 0.0f, 0.0f, -1.0f };
    bool present = true;   // false: the hand isn't where the cameras can see it at all (in a lap, behind the back)
};

enum class PicoLoss : uint8_t { None = 0, Dropout, Range, Occluded, Absent };
inline const char* pico_loss_name(PicoLoss c) {
    switch (c) {
        case PicoLoss::Dropout: return "drop-out";
        case PicoLoss::Range: return "range";
        case PicoLoss::Occluded: return "covered";
        case PicoLoss::Absent: return "out of sight";
        default: return "none";
    }
}

// Where a hand is from the headset, and how well the cameras see it.
struct PicoView {
    float dist = 0.0f;          // eye to the palm (m)
    float depth = 0.0f;         // along the head's forward axis (m)
    float up_deg = 0.0f;        // above (+) or below (-) the forward axis
    float aside_deg = 0.0f;     // right (+) or left (-) of it
    float q_range = 1.0f;       // the range's factor (distance and angles), 0..1
    float q_occ = 1.0f;         // the other hand's cover, 0..1
    const char* limit = "-";    // the range limit that is worst now ("far", "near", "up", "down", "left", "right"; "-": none)
};

// What the runtime reports for one hand this frame (xrLocateHandJointsEXT, and the aim pose).
struct PicoHandReport {
    bool tracked = false;   // active, with every joint's position valid
    std::array<glm::vec3, kHandJointCount> joints{};
    std::array<float, kHandJointCount> radii{};
    bool aim_valid = false;
    glm::vec3 aim_origin{ 0.0f };
    glm::vec3 aim_dir{ 0.0f, 0.0f, -1.0f };
    // About the sample it comes from (not the runtime's: for the bot's log and the tests)
    double sample_t = -1.0;           // when the cameras took it
    uint64_t sample_n = 0;            // which sample (counts up by one a sample)
    PicoLoss cause = PicoLoss::None;  // why it isn't tracked
    int glitch = 0;                   // 1: the whole joint set jumped in this sample, 2: one finger did
    PicoView view;
};

struct PicoHandStats {
    int samples = 0, tracked_samples = 0;
    int losses[5] = {};            // started, by PicoLoss
    double lost_sec[5] = {};       // time lost (sample time), by PicoLoss
    int lengths[6] = {};           // ended losses by length: < 0.1, 0.1-0.2, 0.2-0.35, 0.35-0.4, 0.4-1, over 1 s
    float longest_sec = 0.0f;
    int glitches_whole = 0, glitches_finger = 0;
};

// A deterministic generator (xorshift64*), and normal draws (Box-Muller).
class PicoRng {
public:
    explicit PicoRng(uint64_t seed = 1) : s_(seed * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull) { if (!s_) s_ = 1; }
    uint32_t next() {
        s_ ^= s_ >> 12;
        s_ ^= s_ << 25;
        s_ ^= s_ >> 27;
        return static_cast<uint32_t>((s_ * 0x2545F4914F6CDD1Dull) >> 32);
    }
    float uni() { return static_cast<float>(next() >> 8) * (1.0f / 16777216.0f); }   // [0, 1)
    float range(float a, float b) { return a + (b - a) * uni(); }
    float gauss() {
        if (has_spare_) { has_spare_ = false; return spare_; }
        const float u1 = std::max(uni(), 1e-7f), u2 = uni();
        const float r = std::sqrt(-2.0f * std::log(u1)), a = 6.28318530718f * u2;
        spare_ = r * std::sin(a);
        has_spare_ = true;
        return r * std::cos(a);
    }
    glm::vec3 gauss3() { const float x = gauss(), y = gauss(); return { x, y, gauss() }; }
    glm::vec3 unit3() {
        for (;;) {
            const glm::vec3 v = gauss3();
            const float l = glm::length(v);
            if (l > 1e-4f) return v / l;
        }
    }

private:
    uint64_t s_;
    float spare_ = 0.0f;
    bool has_spare_ = false;
};

inline float pico_smoothstep(float a, float b, float x) {
    const float t = std::clamp((x - a) / std::max(b - a, 1e-6f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// How the cameras see a hand whose palm is at `palm` (and the other hand's at `other`, if it is there).
inline PicoView pico_view(const PicoTrackerParams& p, const HeadPose& head, const glm::vec3& palm, const glm::vec3* other) {
    PicoView v;
    const glm::vec3 f = glm::normalize(head.forward), u = glm::normalize(head.up), r = glm::normalize(head.right);
    const glm::vec3 d = palm - head.pos;
    v.dist = glm::length(d);
    v.depth = glm::dot(d, f);
    v.up_deg = glm::degrees(std::atan2(glm::dot(d, u), v.depth));
    v.aside_deg = glm::degrees(std::atan2(glm::dot(d, r), v.depth));
    struct F { float q; const char* name; };
    const F fs[] = {
        { 1.0f - pico_smoothstep(p.far_m, p.far_m + p.far_band_m, v.dist), "far" },
        { pico_smoothstep(p.near_m, p.near_m + p.near_band_m, v.dist), "near" },
        { 1.0f - pico_smoothstep(p.up_deg, p.up_deg + p.angle_band_deg, v.up_deg), "up" },
        { 1.0f - pico_smoothstep(p.down_deg, p.down_deg + p.angle_band_deg, -v.up_deg), "down" },
        { 1.0f - pico_smoothstep(p.right_deg, p.right_deg + p.angle_band_deg, v.aside_deg), "right" },
        { 1.0f - pico_smoothstep(p.left_deg, p.left_deg + p.angle_band_deg, -v.aside_deg), "left" },
    };
    float worst = 1.0f;
    v.q_range = 1.0f;
    for (const auto& x : fs) {
        v.q_range *= x.q;
        if (x.q < worst) { worst = x.q; v.limit = x.name; }
    }
    if (other) {
        const glm::vec3 o = *other - head.pos;
        const float od = glm::length(o);
        if (od > 1e-3f && v.dist > 1e-3f && od < v.dist - 0.02f) {   // the other hand is nearer the eye: it can cover this one
            const float sep = std::acos(std::clamp(glm::dot(o / od, d / v.dist), -1.0f, 1.0f));
            const float rt = std::asin(std::min(1.0f, p.hand_radius_m / v.dist));
            const float ro = std::asin(std::min(1.0f, p.hand_radius_m / od));
            const float overlap = std::clamp(1.0f - sep / std::max(rt + ro, 1e-4f), 0.0f, 1.0f);
            v.q_occ = 1.0f - overlap;
        }
    }
    return v;
}

// --- The hand itself ---------------------------------------------------------------------------------------------------------
// A real hand's shape, built on synthesize_hand_joints's open hand (its palm, wrist, knuckles and proportions), with what that
// function only sketches made real, as the joint readers need it (hand_filter.cpp): in a pinch the thumb's tip meets the
// index's (pinch_gap_m apart, the joints at the two fingertips' ends with their pads together: ASSUMED 12 mm), in a fist the
// fingers curl into the palm, and a pointing hand curls all but the index. relax: how far an open hand's fingers bend.
struct BareHandShape {
    float pinch = 0.0f, fist = 0.0f, point = 0.0f;
    float relax = 0.5f;            // ASSUMED: a relaxed hand's fingers bend a little
    float pinch_gap_m = 0.012f;
};

// The hand in its own frame: the wrist at the origin, the fingers along -Z, the palm facing -Y (synthesize_hand_joints's).
inline std::array<glm::vec3, kHandJointCount> bare_hand_local(int hand, const BareHandShape& s) {
    std::array<glm::vec3, kHandJointCount> J{};
    std::array<float, kHandJointCount> radii{};
    synthesize_hand_joints(hand, glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), 0.0f, 0.0f, J, radii);
    const float sx = hand == kHandRight ? 1.0f : -1.0f;
    auto mir = [sx](float x, float y, float z) { return glm::vec3(x * sx, y, z); };
    const float pinch = std::clamp(s.pinch, 0.0f, 1.0f), fist = std::clamp(s.fist, 0.0f, 1.0f), point = std::clamp(s.point, 0.0f, 1.0f);
    const float curl_all = std::max(fist, point);
    // A finger curled by k, its bend shared over its three joints as synthesize_hand_joints shares it (0.55, 1.15, 1.65 x k).
    auto curl = [&J](int base, float k) {
        const float l1 = glm::length(J[base + 2] - J[base + 1]), l2 = glm::length(J[base + 3] - J[base + 2]),
                    l3 = glm::length(J[base + 4] - J[base + 3]);
        const float c1 = 0.55f * k, c2 = 1.15f * k, c3 = 1.65f * k;
        J[base + 2] = J[base + 1] + glm::vec3(0.0f, -std::sin(c1) * l1, -std::cos(c1) * l1);
        J[base + 3] = J[base + 2] + glm::vec3(0.0f, -std::sin(c2) * l2, -std::cos(c2) * l2);
        J[base + 4] = J[base + 3] + glm::vec3(0.0f, -std::sin(c3) * l3, -std::cos(c3) * l3);
    };
    // The index: bent to meet the thumb in a pinch (k 1.0), curled in a fist (2.3), straight when pointing.
    float ki = s.relax + (1.0f - s.relax) * pinch;
    ki = ki + (2.3f - ki) * fist;
    ki = ki + (0.0f - ki) * point;
    curl(kJointIndexMeta, ki);
    // The others: a little more bent in a pinch (as synthesize_hand_joints has them), curled into the palm in a fist or a point
    // (k 2.4: the tip turned back toward the wrist, which the fist reader wants: hand_filter.cpp's curl past about 100 deg).
    const int others[3] = { kJointMiddleMeta, kJointRingMeta, kJointLittleMeta };
    const float pinch_bend[3] = { 0.18f, 0.22f, 0.25f };
    for (int i = 0; i < 3; ++i) {
        const float k = s.relax + pinch * pinch_bend[i];
        curl(others[i], k + (2.4f - k) * curl_all);
    }
    // The thumb: open as synthesize_hand_joints has it; in a pinch its tip on the index's tip; in a fist or a point folded over
    // the middle finger's middle bone.
    const glm::vec3 meta = J[kJointThumbMeta], prox0 = J[kJointThumbProx], dist0 = J[kJointThumbDist], tip0 = J[kJointThumbTip];
    const glm::vec3 gap_dir = glm::normalize(mir(-0.35f, -0.75f, 0.55f));
    const glm::vec3 tip_p = J[kJointIndexTip] + gap_dir * s.pinch_gap_m;
    const glm::vec3 prox_p = prox0 + mir(0.006f, -0.010f, -0.010f);
    const glm::vec3 dist_p = glm::mix(prox_p, tip_p, 0.55f) + mir(-0.006f, -0.004f, 0.0f);
    const glm::vec3 tip_f = J[kJointMiddleInter] + mir(-0.010f, -0.016f, 0.0f);
    const glm::vec3 prox_f = prox0 + mir(0.008f, -0.012f, -0.004f);
    const glm::vec3 dist_f = glm::mix(prox_f, tip_f, 0.55f) + mir(-0.004f, -0.006f, 0.0f);
    const float wf = curl_all, wp = pinch * (1.0f - curl_all), wo = 1.0f - wf - wp;
    J[kJointThumbMeta] = meta;
    J[kJointThumbProx] = prox0 * wo + prox_p * wp + prox_f * wf;
    J[kJointThumbDist] = dist0 * wo + dist_p * wp + dist_f * wf;
    J[kJointThumbTip] = tip0 * wo + tip_p * wp + tip_f * wf;
    return J;
}

// The wrist's turn that points the fingers along finger_dir with the palm facing palm_normal (made square to it).
inline glm::quat bare_hand_rot(const glm::vec3& finger_dir, const glm::vec3& palm_normal) {
    const glm::vec3 z = -glm::normalize(finger_dir);
    glm::vec3 y = -palm_normal;
    y -= z * glm::dot(y, z);
    if (glm::length(y) < 1e-4f) {
        y = std::fabs(z.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
        y -= z * glm::dot(y, z);
    }
    y = glm::normalize(y);
    const glm::vec3 x = glm::cross(y, z);
    return glm::normalize(glm::quat_cast(glm::mat3(x, y, z)));
}

// --- The tracker ---------------------------------------------------------------------------------------------------------------
class PicoHandTracker {
public:
    explicit PicoHandTracker(const PicoTrackerParams& p = {}, uint64_t seed = 1) : p_(p), rng_(seed) {}

    const PicoTrackerParams& params() const { return p_; }
    const PicoHandReport& report(int h) const { return hands_[h].out; }
    const PicoHandStats& stats(int h) const { return hands_[h].stats; }
    // How the cameras see each hand now (the real hand, this frame).
    const PicoView& view_now(int h) const { return hands_[h].view_now; }

    // now: seconds, counting up; head: the eye this frame; truth: both hands (kHandLeft, kHandRight).
    void step(double now, const HeadPose& head, const PicoHandTruth truth[2]) {
        if (next_sample_t_ < 0.0 || now - next_sample_t_ > 0.5) next_sample_t_ = now;   // the first frame, or after a long pause
        for (int h = 0; h < 2; ++h) {
            const glm::vec3 other = truth[1 - h].joints[kJointPalm];
            hands_[h].view_now = pico_view(p_, head, truth[h].joints[kJointPalm], truth[1 - h].present ? &other : nullptr);
        }
        const double period = 1.0 / std::max(1.0f, p_.sample_hz);
        while (next_sample_t_ <= now) {
            sample(next_sample_t_, period, head, truth);
            next_sample_t_ += period;
        }
        for (auto& hs : hands_) {
            while (!hs.queue.empty() && hs.queue.front().release_t <= now) {
                hs.out = hs.queue.front().rep;
                hs.queue.pop_front();
            }
        }
    }

private:
    struct Pending { double release_t; PicoHandReport rep; };
    struct HandModel {
        bool lost = true;                 // until first seen
        PicoLoss cause = PicoLoss::Absent;
        double lost_at = 0.0, lost_until = 0.0;
        bool ever = false;
        glm::vec3 wander{ 0.0f };
        double last_release = -1.0;
        std::deque<Pending> queue;
        PicoHandReport out;
        PicoHandStats stats;
        PicoView view_now;
    };

    static bool tipish(int j) {
        return j == kJointThumbDist || j == kJointThumbTip || j == kJointIndexDist || j == kJointIndexTip || j == kJointMiddleDist ||
               j == kJointMiddleTip || j == kJointRingDist || j == kJointRingTip || j == kJointLittleDist || j == kJointLittleTip;
    }
    static int length_bucket(float s) { return s < 0.1f ? 0 : s < 0.2f ? 1 : s < 0.35f ? 2 : s < 0.4f ? 3 : s < 1.0f ? 4 : 5; }

    float dropout_length(float period) {
        const float one = std::max(period, 0.004f);
        if (rng_.uni() < p_.long_dropout_chance) return rng_.range(std::max(p_.dropout_max_sec, one), std::max(p_.long_dropout_max_sec, one));
        const float hi = std::max(p_.dropout_max_sec, one);
        const float u = std::pow(rng_.uni(), std::max(0.1f, p_.dropout_len_skew));
        return one * std::pow(hi / one, u);
    }

    void lose(HandModel& m, PicoLoss c, double tc, double until) {
        m.lost = true;
        m.cause = c;
        m.lost_at = tc;
        m.lost_until = until;
        ++m.stats.losses[static_cast<int>(c)];
    }

    void sample(double tc, double period, const HeadPose& head, const PicoHandTruth truth[2]) {
        const float dts = static_cast<float>(period);
        for (int h = 0; h < 2; ++h) {
            HandModel& m = hands_[h];
            const PicoHandTruth& t = truth[h];
            const glm::vec3 other = truth[1 - h].joints[kJointPalm];
            const PicoView v = pico_view(p_, head, t.joints[kJointPalm], truth[1 - h].present ? &other : nullptr);
            const float q = v.q_range * v.q_occ;
            ++m.stats.samples;
            // The slow wander goes on whether or not the hand is seen (HH hand_test.cpp:303).
            m.wander = m.wander * std::exp(-dts / std::max(p_.wander_tau_sec, 1e-3f)) +
                       rng_.gauss3() * (p_.wander_m * std::sqrt(2.0f * dts / std::max(p_.wander_tau_sec, 1e-3f)));
            // Lost and found.
            if (!t.present) {
                if (!m.lost) lose(m, PicoLoss::Absent, tc, tc + p_.reacquire_sec);
                m.lost_until = std::max(m.lost_until, tc + p_.reacquire_sec);
            } else if (m.lost) {
                // Found again once the loss has run its time, on a sample with probability q (at once well in view).
                const bool found = tc >= m.lost_until && (q >= 1.0f || rng_.uni() < q);
                if (found) {
                    if (m.ever) {
                        const float len = static_cast<float>(tc - m.lost_at);
                        m.stats.lost_sec[static_cast<int>(m.cause)] += len;
                        ++m.stats.lengths[length_bucket(len)];
                        m.stats.longest_sec = std::max(m.stats.longest_sec, len);
                    }
                    m.lost = false;
                    m.cause = PicoLoss::None;
                    m.ever = true;
                }
            } else {
                const float p_drop = 1.0f - std::exp(-p_.dropout_per_min / 60.0f * dts);
                const float qr = std::max(v.q_range, 1e-4f), qo = std::max(v.q_occ, 1e-4f);
                const float p_range = v.q_range <= 0.0f ? 1.0f : 1.0f - std::exp(-p_.range_loss_hz * (1.0f - qr) / qr * dts);
                const float p_occ = v.q_occ <= 0.0f ? 1.0f : 1.0f - std::exp(-p_.occlusion_loss_hz * (1.0f - qo) / qo * dts);
                if (rng_.uni() < p_drop) lose(m, PicoLoss::Dropout, tc, tc + dropout_length(dts));
                else if (rng_.uni() < p_range) lose(m, PicoLoss::Range, tc, tc + p_.reacquire_sec);
                else if (rng_.uni() < p_occ) lose(m, PicoLoss::Occluded, tc, tc + p_.reacquire_sec);
            }
            // The sample.
            PicoHandReport r;
            r.sample_t = tc;
            r.sample_n = ++sample_n_[h];
            r.view = v;
            r.radii.fill(p_.radius_m);
            if (!m.lost) {
                ++m.stats.tracked_samples;
                const float worse = 1.0f + p_.range_tremble_gain * (1.0f - v.q_range) + p_.occlusion_tremble_gain * (1.0f - v.q_occ);
                const glm::vec3 whole = rng_.gauss3() * (p_.tremble_whole_m * worse) + m.wander;
                for (int j = 0; j < kHandJointCount; ++j) {
                    r.joints[j] = t.joints[j] + whole + rng_.gauss3() * ((tipish(j) ? p_.tremble_tip_m : p_.tremble_joint_m) * worse);
                }
                glm::vec3 jump(0.0f);
                if (rng_.uni() < 1.0f - std::exp(-p_.glitch_per_min / 60.0f * dts)) {
                    jump = rng_.unit3() * rng_.range(p_.glitch_min_m, p_.glitch_max_m);
                    if (rng_.uni() < p_.finger_glitch_share) {
                        r.glitch = 2;
                        ++m.stats.glitches_finger;
                        const int finger = static_cast<int>(rng_.uni() * 5.0f) % 5;   // thumb, index, middle, ring, little
                        const int first = finger == 0 ? kJointThumbMeta : kJointIndexMeta + (finger - 1) * 5;
                        const int n = finger == 0 ? 4 : 5;
                        for (int j = first + 1; j < first + n; ++j) r.joints[j] += jump * (static_cast<float>(j - first) / (n - 1));
                        jump = glm::vec3(0.0f);
                    } else {
                        r.glitch = 1;
                        ++m.stats.glitches_whole;
                        for (auto& p : r.joints) p += jump;
                    }
                }
                r.tracked = true;
                r.aim_valid = true;
                r.aim_origin = t.aim_origin + whole + jump;
                const float lever = std::max(0.2f, glm::length(t.aim_origin - head.pos));   // the aim swings on the arm
                r.aim_dir = glm::normalize(t.aim_dir + rng_.gauss3() * (p_.tremble_whole_m * worse / lever));
            } else {
                r.tracked = false;
                r.cause = m.cause;
                if (p_.stale_aim_when_lost) {
                    r.aim_valid = true;
                    r.aim_origin = head.pos + head.right * 0.03f + head.up * 0.03f + head.forward * 0.05f;
                    r.aim_dir = head.forward;
                }
            }
            // Out to the app after the latency, in order.
            double rel = tc + p_.latency_sec + (p_.latency_jitter_sec > 0.0f ? rng_.range(-p_.latency_jitter_sec, p_.latency_jitter_sec) : 0.0f);
            rel = std::max(rel, m.last_release);
            m.last_release = rel;
            m.queue.push_back({ rel, r });
        }
    }

    PicoTrackerParams p_;
    PicoRng rng_;
    HandModel hands_[2];
    double next_sample_t_ = -1.0;
    uint64_t sample_n_[2] = { 0, 0 };
};

} // namespace warlok::xr
