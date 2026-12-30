#include "xr/hand_filter.h"

#include <algorithm>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/quaternion.hpp>
#include <cmath>

namespace warlok::xr {

namespace {

constexpr float kTwoPi = 6.28318530718f;

float alpha_from_cutoff(float cutoff, float dt) {
    const float tau = 1.0f / (kTwoPi * std::max(cutoff, 0.001f));
    return 1.0f / (1.0f + tau / std::max(dt, 1e-4f));
}

} // namespace

// FOneEuro3::Step / FOneEuroQ::Step (WarlokXRGhostHands.cpp:110-131).
glm::vec3 OneEuroVec3::step(const glm::vec3& v, float dt, float min_cut, float beta, float d_cut) {
    if (!ok || dt <= 1e-5f) { x = v; dx = glm::vec3(0.0f); ok = true; return x; }
    dx = glm::mix(dx, (v - x) / dt, alpha_from_cutoff(d_cut, dt));
    x = glm::mix(x, v, alpha_from_cutoff(min_cut + beta * glm::length(dx), dt));
    return x;
}

glm::quat OneEuroQuat::step(const glm::quat& in, float dt, float min_cut, float beta, float d_cut) {
    glm::quat v = glm::normalize(in);
    if (!ok || dt <= 1e-5f) { q = v; w = glm::vec3(0.0f); ok = true; return q; }
    if (glm::dot(q, v) < 0.0f) v = -v;
    const glm::quat d = v * glm::inverse(q);
    float angle = glm::angle(d);
    glm::vec3 axis = glm::axis(d);
    if (angle > 3.14159265f) angle -= 6.28318531f;
    const glm::vec3 wv = axis * (angle / dt);
    w = glm::mix(w, wv, alpha_from_cutoff(d_cut, dt));
    q = glm::normalize(glm::slerp(q, v, alpha_from_cutoff(min_cut + beta * glm::length(w), dt)));
    return q;
}

namespace {

bool finite3(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// BuildHandFrameM: the rigid 10-joint hand frame in metres; false for a skeleton that isn't a hand.
bool hand_frame(const std::array<glm::vec3, kHandJointCount>& P, glm::vec3& at, glm::quat& rot) {
    for (const auto& p : P) if (!finite3(p)) return false;
    const glm::vec3 knuckles = (P[7] + P[12] + P[17] + P[22]) * 0.25f;
    const glm::vec3 back = P[1] - knuckles;
    const float len = glm::length(back);
    if (len < 0.04f || len > 0.16f) return false;   // wrist to knuckles: 7-10 cm on a real hand
    const glm::vec3 z = back / len;
    const glm::vec3 side = (P[22] + P[21]) - (P[7] + P[6]);
    glm::vec3 y = glm::cross(z, side * 0.5f);
    const float ly = glm::length(y);
    if (ly < 0.012f) return false;                  // collapsed knuckles
    y /= ly;
    const glm::vec3 x = glm::normalize(glm::cross(y, z));
    static const int rigid[] = { 0, 1, 6, 11, 16, 21, 7, 12, 17, 22 };
    glm::vec3 c(0.0f);
    for (int j : rigid) c += P[j];
    at = c * 0.1f;
    rot = glm::normalize(glm::quat_cast(glm::mat3(x, y, z)));
    return true;
}

// RadiiLookRealM / FitHandRadiiM: the runtime's radii when they look like a hand's, else radii from the bone lengths.
bool radii_look_real(const std::array<float, kHandJointCount>& r) {
    if (!(r[10] > 0.003f && r[10] < 0.0105f && r[0] > 0.006f && r[0] < 0.03f)) return false;
    float lo = r[0], hi = r[0];
    for (int j = 1; j < kHandJointCount; ++j) { lo = std::min(lo, r[j]); hi = std::max(hi, r[j]); }
    if (hi - lo < 0.0015f) return false;
    return r[10] < 0.92f * r[7];
}

bool fit_radii(const std::array<glm::vec3, kHandJointCount>& P, std::array<float, kHandJointCount>& r, bool force) {
    if (radii_look_real(r) && !force) return false;
    const float len = glm::length(P[11] - P[1]) + glm::length(P[12] - P[11]) + glm::length(P[13] - P[12]) +
                      glm::length(P[14] - P[13]) + glm::length(P[15] - P[14]);
    const float k = std::clamp(len / 0.190f, 0.75f, 1.30f);   // the middle finger's chain against a 190 mm hand
    r[0] = 0.012f * k;
    r[1] = 0.018f * k;
    static const float thumb[4] = { 0.0120f, 0.0105f, 0.0092f, 0.0082f };
    for (int j = 0; j < 4; ++j) r[2 + j] = thumb[j] * k;
    static const float finger[5] = { 0.0110f, 0.0095f, 0.0085f, 0.0078f, 0.0070f };
    for (int f = 0; f < 4; ++f) for (int j = 0; j < 5; ++j) r[6 + f * 5 + j] = finger[j] * k * (f == 3 ? 0.88f : 1.0f);
    return true;
}

} // namespace

void JointFilter::reset() {
    state_ = State::None;
    root_f_.reset();
    rot_f_.reset();
    for (auto& f : local_f_) f.reset();
    blend_t_ = blend_len_ = 0.0f;
    prev_ok_ = false;
    vel_ = coast_vel_ = glm::vec3(0.0f);
    lost_for_ = track_alpha_ = 0.0f;
}

void JointFilter::build_out(const glm::vec3& at, const glm::quat& rot, const std::array<glm::vec3, kHandJointCount>& local) {
    for (int j = 0; j < kHandJointCount; ++j) out_pos_[j] = at + rot * local[j];
}

// FHandFilter::Step (WarlokXRGhostHands.cpp:173-283).
bool JointFilter::step(const std::array<glm::vec3, kHandJointCount>* raw, const std::array<float, kHandJointCount>& raw_radii,
                       float dt, float grace_sec) {
    constexpr float kRootMinCut = 1.6f, kRootBeta = 30.0f;
    constexpr float kRotMinCut = 1.6f, kRotBeta = 2.5f;
    constexpr float kFingerMinCut = 1.5f, kFingerBeta = 12.0f;
    constexpr float kDCut = 1.5f;
    constexpr float kReacquireSpeed = 0.5f, kReacquireMin = 0.06f, kReacquireMax = 0.35f;
    constexpr float kCarryTau = 0.06f, kCarryMax = 0.025f;
    const float sdt = std::clamp(dt, 1e-4f, 0.1f);

    glm::vec3 fp(0.0f);
    glm::quat fq(1.0f, 0.0f, 0.0f, 0.0f);
    bool seen = raw && hand_frame(*raw, fp, fq);
    if (raw && !seen) ++glitches;
    // An impossible single-frame jump over 15 cm: ride it out like a dropout.
    if (seen && state_ == State::Tracked && glm::length(fp - real_p_) > 0.15f) { seen = false; ++glitches; }
    // One-sample jumps of 3 to 15 cm that come straight back (a glitch, not a hand), counted on the index tip for the headset
    // log and nothing more: whether to gate them waits on their real rate (docs/XR_RELEASE_GOAL.md, decision 11). The runtime
    // may repeat a sample between its own updates, so only a tip that changed is a new sample.
    if (seen && state_ == State::Tracked) {
        const glm::vec3 tip = (*raw)[kJointIndexTip];
        if (!spk_have_) {
            spk_last_ = tip;
            spk_have_ = true;
            spk_left_ = 0;
        } else if (glm::length(tip - spk_last_) > 1e-5f) {
            const float step = glm::length(tip - spk_last_);
            bool counted = false;
            if (spk_left_ > 0) {
                if (glm::length(tip - spk_anchor_) < 0.3f * spk_out_) { ++spikes; counted = true; spk_left_ = 0; }
                else --spk_left_;
            }
            if (!counted && spk_left_ == 0 && step > 0.03f && step <= 0.15f) { spk_anchor_ = spk_last_; spk_out_ = step; spk_left_ = 2; }
            spk_last_ = tip;
        }
    } else if (!seen) {
        spk_have_ = false;
    }
    if (seen) {
        std::array<glm::vec3, kHandJointCount> local{};
        const glm::quat inv = glm::inverse(fq);
        for (int j = 0; j < kHandJointCount; ++j) local[j] = inv * ((*raw)[j] - fp);
        const bool back = state_ == State::Coasting;
        if (state_ != State::Tracked) {
            root_f_.reset();
            rot_f_.reset();
            for (auto& f : local_f_) f.reset();
            prev_ok_ = false;
        }
        const glm::vec3 ffp = root_f_.step(fp, sdt, kRootMinCut, kRootBeta, kDCut);
        const glm::quat ffq = rot_f_.step(fq, sdt, kRotMinCut, kRotBeta, kDCut);
        std::array<glm::vec3, kHandJointCount> fl{};
        for (int j = 0; j < kHandJointCount; ++j) fl[j] = local_f_[j].step(local[j], sdt, kFingerMinCut, kFingerBeta, kDCut);
        if (back) {
            off_p_ = frame_p_ - ffp;
            off_q_ = glm::normalize(frame_q_ * glm::inverse(ffq));
            for (int j = 0; j < kHandJointCount; ++j) off_l_[j] = shown_local_[j] - fl[j];
            const float jump = glm::length(out_pos_[0] - (ffp + ffq * fl[0]));
            blend_len_ = std::clamp(jump / kReacquireSpeed, kReacquireMin, kReacquireMax);
            blend_t_ = blend_len_;
        }
        glm::vec3 sp = ffp;
        glm::quat sq = ffq;
        std::array<glm::vec3, kHandJointCount> sl = fl;
        if (blend_t_ > 0.0f) {
            float w = std::clamp(blend_t_ / std::max(blend_len_, 1e-4f), 0.0f, 1.0f);
            w = w * w * (3.0f - 2.0f * w);
            sp = ffp + off_p_ * w;
            sq = glm::normalize(glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), off_q_, w) * ffq);
            for (int j = 0; j < kHandJointCount; ++j) sl[j] = fl[j] + off_l_[j] * w;
            blend_t_ = std::max(0.0f, blend_t_ - sdt);
        }
        frame_p_ = sp;
        frame_q_ = sq;
        real_p_ = fp;
        shown_local_ = sl;
        out_radii_ = raw_radii;
        build_out(sp, sq, sl);
        if (fit_radii(out_pos_, out_radii_, radii_model_)) radii_model_ = true;
        vel_ = prev_ok_ ? glm::mix(vel_, (sp - prev_p_) / sdt, 1.0f - std::exp(-sdt / 0.05f)) : glm::vec3(0.0f);
        prev_p_ = sp;
        prev_ok_ = true;
        state_ = State::Tracked;
        lost_for_ = 0.0f;
        track_alpha_ = 1.0f;
        return true;
    }
    if (state_ == State::None) return false;
    if (state_ == State::Tracked) {
        coast_p_ = frame_p_;
        coast_q_ = frame_q_;
        const float s = glm::length(vel_);
        coast_vel_ = s > 1.5f ? vel_ * (1.5f / s) : vel_;
        lost_for_ = 0.0f;
        state_ = State::Coasting;
    }
    lost_for_ += sdt;
    if (grace_sec <= 0.0f || lost_for_ > grace_sec) { reset(); return false; }
    glm::vec3 d = coast_vel_ * (kCarryTau * (1.0f - std::exp(-lost_for_ / kCarryTau)));
    const float dl = glm::length(d);
    if (dl > kCarryMax) d *= kCarryMax / dl;
    frame_p_ = coast_p_ + d;
    frame_q_ = coast_q_;
    build_out(frame_p_, frame_q_, shown_local_);
    track_alpha_ = std::clamp(1.0f - lost_for_ / grace_sec, 0.0f, 1.0f);
    prev_ok_ = false;
    return true;
}

void HandTrackerFilter::reset() {
    joints_.reset();
    prev_pinch_ = false;
    prev_grasp_ = false;
    pinch_release_hold_ = 0.0f;
    grasp_release_hold_ = 0.0f;
}

// A bare hand is read from its joints alone, as Heavenly Hollow's (src/game/hands.cpp readHand, game.cpp conditionInput)
// and Unreal's (WarlokXRGhostHands.cpp ReadHand, WarlokXRPlayerController.cpp:143-172, 3360-3386): the palm, the pinch
// and the fist. The runtime's own pinch, grasp and grip are not used for it: PICO's grasp reads 0.5 to 0.75 on a relaxed
// hand, its grip doesn't sit in the hand as OpenXR describes, and its joint radii are 15 mm everywhere. Before 2026-12-05
// the engine mixed them in (pinch = max of the two, a fist from PICO's grasp value), so a relaxed hand read as a fist
// that never opened, and the hourglass or the drawer, once touched, held every pinch after it (playtest 27, Justin:
// "hand tracking is broken": not shown, frozen, in the wrong place or shape, pinch does nothing).
void HandTrackerFilter::update(HandState& io_hand,
                               bool raw_tracked,
                               bool raw_joints_valid,
                               const std::array<glm::vec3, kHandJointCount>& raw_joints,
                               const std::array<float, kHandJointCount>& raw_radii,
                               bool raw_has_palm_pose,
                               const glm::vec3& raw_palm_pos,
                               const glm::quat& raw_palm_rot,
                               float raw_pinch_value,
                               float raw_grasp_value,
                               bool raw_aim_valid,
                               const glm::vec3& raw_aim_origin,
                               const glm::vec3& raw_aim_dir,
                               float dt,
                               bool right_hand,
                               bool value_gestures,
                               bool controller) {
    const bool prev_pinch = prev_pinch_;
    const bool prev_grasp = prev_grasp_;

    const bool have = joints_.step((raw_tracked && raw_joints_valid) ? &raw_joints : nullptr, raw_radii, dt);
    io_hand.tracked = have || raw_tracked;
    io_hand.joints_valid = have;
    io_hand.lost_sec = have ? joints_.lost_for() : 0.0f;

    // The strengths, and the thresholds they press and let go at (Unreal: warlok.XR.HandPinchOn 0.78 / Off 0.42 held
    // 0.08 s; HandGraspOn 0.95 / Off 0.6 held 0.12 s, and a fist starts only while no pinch is held). A controller's
    // trigger and squeeze: 0.65 / 0.40.
    float pinch = raw_pinch_value, grasp = raw_grasp_value;
    float pinch_on = 0.78f, pinch_off = 0.42f, pinch_hold = 0.08f;
    float grasp_on = 0.95f, grasp_off = 0.60f, grasp_hold = 0.12f;
    if (controller || value_gestures) { pinch_on = grasp_on = 0.65f; pinch_off = grasp_off = 0.40f; pinch_hold = grasp_hold = 0.0f; }

    if (have) {
        const auto& J = joints_.pos();
        io_hand.joints = J;
        io_hand.radii = joints_.radii();
        io_hand.wrist_pos = J[kJointWrist];
        io_hand.index_tip = J[kJointIndexTip];
        io_hand.thumb_tip = J[kJointThumbTip];
        io_hand.pinch_pos = 0.5f * (io_hand.index_tip + io_hand.thumb_tip);

        // The palm from the joints' positions (HH palmAxes): -Z along the fingers, -Y out of the palm, on either hand.
        const glm::vec3 fwd = glm::normalize(J[kJointMiddleProx] - J[kJointWrist] + glm::vec3(0.0f, 0.0f, -1e-6f));
        glm::vec3 side = J[kJointLittleProx] - J[kJointIndexProx];
        if (!right_hand) side = -side;
        const glm::vec3 z = -fwd;
        glm::vec3 y = glm::cross(z, side);
        y = glm::length(y) > 1e-6f ? glm::normalize(y) : glm::vec3(0.0f, 1.0f, 0.0f);   // out of the back of the hand
        const glm::vec3 x = glm::normalize(glm::cross(y, z));
        io_hand.palm_rot = glm::normalize(glm::quat_cast(glm::mat3(x, y, z)));
        const float pr = io_hand.radii[kJointPalm];
        io_hand.palm_pos = J[kJointPalm] - y * ((pr > 0.004f && pr < 0.03f) ? pr : 0.012f);   // on the palm's surface
        io_hand.hand_dir = fwd;

        if (!value_gestures) {
            // How far a finger is curled: its metacarpal against the line from the knuckle to the tip.
            auto curl = [&J](int meta, int prox, int tip) {
                const glm::vec3 a = glm::normalize(J[prox] - J[meta] + glm::vec3(1e-7f));
                const glm::vec3 b = glm::normalize(J[tip] - J[prox] + glm::vec3(1e-7f));
                return std::clamp((0.95f - glm::dot(a, b)) / 1.5f, 0.0f, 1.0f);
            };
            const float c2 = curl(kJointMiddleMeta, kJointMiddleProx, kJointMiddleTip);
            const float c3 = curl(kJointRingMeta, kJointRingProx, kJointRingTip);
            const float c4 = curl(kJointLittleMeta, kJointLittleProx, kJointLittleTip);
            // The pinch: thumb and index tips 1.8 cm apart or less is 1, 4.8 cm or more is 0, on a 19 cm hand.
            const float mid = glm::length(J[kJointMiddleMeta] - J[kJointWrist]) + glm::length(J[kJointMiddleProx] - J[kJointMiddleMeta]) +
                              glm::length(J[kJointMiddleInter] - J[kJointMiddleProx]) + glm::length(J[kJointMiddleDist] - J[kJointMiddleInter]) +
                              glm::length(J[kJointMiddleTip] - J[kJointMiddleDist]);
            const float scale = mid > 0.05f ? std::clamp(mid / 0.19f, 0.75f, 1.30f) : 1.0f;
            const float tips = glm::length(io_hand.thumb_tip - io_hand.index_tip) / scale;
            pinch = 1.0f - glm::smoothstep(0.018f, 0.048f, tips);
            // The fist: the middle, ring and little fingers curled past a relaxed hand's third (the index is left out: it points).
            grasp = std::clamp(((c2 + c3 + c4) / 3.0f - 0.30f) / 0.50f, 0.0f, 1.0f);
        }

        if (raw_aim_valid) {
            io_hand.aim_origin = raw_aim_origin;
            io_hand.aim_dir = glm::normalize(raw_aim_dir);
        } else {
            io_hand.aim_origin = io_hand.pinch_pos;
            const glm::vec3 d = J[kJointIndexTip] - J[kJointIndexProx];
            io_hand.aim_dir = (glm::length(d) > 1e-4f) ? glm::normalize(d) : io_hand.hand_dir;
        }
    } else {
        // No joints: a controller, or a hand the runtime gives only poses for. The palm pose given is in the game's
        // convention already (-Y out of the palm, -Z along the fingers).
        (void)raw_has_palm_pose;
        io_hand.palm_pos = raw_palm_pos;
        io_hand.palm_rot = raw_palm_rot;
        io_hand.wrist_pos = raw_palm_pos;
        io_hand.pinch_pos = raw_aim_valid ? raw_aim_origin : raw_palm_pos;
        io_hand.index_tip = io_hand.pinch_pos;
        io_hand.thumb_tip = io_hand.pinch_pos;
        io_hand.aim_origin = raw_aim_valid ? raw_aim_origin : raw_palm_pos;
        io_hand.aim_dir = raw_aim_valid ? glm::normalize(raw_aim_dir) : (raw_palm_rot * glm::vec3(0, 0, -1));
        io_hand.hand_dir = io_hand.aim_dir;
        if (!raw_tracked) pinch = grasp = 0.0f;   // out of sight: it lets go
    }

    io_hand.pinch_strength = pinch;
    io_hand.grasp_strength = grasp;
    // Pressed at once past the on threshold; let go only once it has stayed under the off threshold for the hold.
    if (!prev_pinch) {
        // A pinch can't start inside a held fist (WarlokXRPlayerController.cpp:3464, !bHandGraspDown): a fist carrying a
        // piece used to gain a pinch as the thumb met the index, and either let-go then dropped it (XR_PORT_AUDIT A5).
        io_hand.pinch_down = pinch > pinch_on && (controller || value_gestures || !prev_grasp);
        pinch_release_hold_ = 0.0f;
    } else if (pinch < pinch_off) {
        pinch_release_hold_ += dt;
        io_hand.pinch_down = pinch_release_hold_ < pinch_hold;
    } else {
        pinch_release_hold_ = 0.0f;
        io_hand.pinch_down = true;
    }
    if (!prev_grasp) {
        io_hand.grasp_down = grasp >= grasp_on && (controller || value_gestures || !io_hand.pinch_down);
        grasp_release_hold_ = 0.0f;
    } else if (grasp < grasp_off) {
        grasp_release_hold_ += dt;
        io_hand.grasp_down = grasp_release_hold_ < grasp_hold;
    } else {
        grasp_release_hold_ = 0.0f;
        io_hand.grasp_down = true;
    }

    io_hand.pinch_pressed = io_hand.pinch_down && !prev_pinch;
    io_hand.pinch_released = !io_hand.pinch_down && prev_pinch;
    io_hand.grasp_pressed = io_hand.grasp_down && !prev_grasp;
    io_hand.grasp_released = !io_hand.grasp_down && prev_grasp;
    io_hand.pinch_released_lag = io_hand.pinch_released ? pinch_release_hold_ : 0.0f;
    io_hand.grasp_released_lag = io_hand.grasp_released ? grasp_release_hold_ : 0.0f;

    prev_pinch_ = io_hand.pinch_down;
    prev_grasp_ = io_hand.grasp_down;
}

void synthesize_hand_joints(int hand_idx,
                            const glm::vec3& wrist_pos,
                            const glm::quat& wrist_rot,
                            float pinch_01,
                            float grasp_01,
                            std::array<glm::vec3, kHandJointCount>& out_joints,
                            std::array<float, kHandJointCount>& out_radii) {
    const float side_sign = (hand_idx == kHandRight) ? 1.0f : -1.0f;
    auto xform = [&](const glm::vec3& local) {
        return wrist_pos + wrist_rot * glm::vec3(local.x * side_sign, local.y, local.z);
    };

    out_joints[kJointWrist] = xform({0.0f, 0.0f, 0.0f});
    out_joints[kJointPalm]  = xform({0.0f, -0.005f, -0.048f});
    out_radii[kJointWrist] = 0.022f;
    out_radii[kJointPalm]  = 0.026f;

    // Thumb (curls inward toward index tip when pinching)
    const float p = std::clamp(pinch_01, 0.0f, 1.0f);
    const float g = std::clamp(grasp_01, 0.0f, 1.0f);
    out_joints[kJointThumbMeta] = xform({-0.024f, -0.008f, -0.022f});
    out_joints[kJointThumbProx] = xform({-0.038f + p * 0.010f, -0.014f - p * 0.004f, -0.052f});
    out_joints[kJointThumbDist] = xform({-0.042f + p * 0.022f, -0.016f - p * 0.008f, -0.078f - p * 0.008f});
    out_joints[kJointThumbTip]  = xform({-0.040f + p * 0.028f, -0.015f - p * 0.008f, -0.100f - p * 0.014f});
    out_radii[kJointThumbMeta] = 0.014f;
    out_radii[kJointThumbProx] = 0.011f;
    out_radii[kJointThumbDist] = 0.0095f;
    out_radii[kJointThumbTip]  = 0.008f;

    auto make_finger = [&](int base, float x_off, float len_scale, float curl) {
        const float c1 = curl * 0.55f;
        const float c2 = curl * 1.15f;
        const float c3 = curl * 1.65f;
        const float l1 = 0.036f * len_scale;
        const float l2 = 0.024f * len_scale;
        const float l3 = 0.019f * len_scale;
        glm::vec3 meta(x_off * 0.65f, 0.0f, -0.026f);
        glm::vec3 prox(x_off, 0.002f, -0.082f);
        glm::vec3 inter = prox + glm::vec3(0.0f, -std::sin(c1) * l1, -std::cos(c1) * l1);
        glm::vec3 dist  = inter + glm::vec3(0.0f, -std::sin(c2) * l2, -std::cos(c2) * l2);
        glm::vec3 tip   = dist  + glm::vec3(0.0f, -std::sin(c3) * l3, -std::cos(c3) * l3);

        out_joints[base + 0] = xform(meta);
        out_joints[base + 1] = xform(prox);
        out_joints[base + 2] = xform(inter);
        out_joints[base + 3] = xform(dist);
        out_joints[base + 4] = xform(tip);

        out_radii[base + 0] = 0.011f;
        out_radii[base + 1] = 0.010f;
        out_radii[base + 2] = 0.0085f;
        out_radii[base + 3] = 0.0075f;
        out_radii[base + 4] = 0.0065f;
    };

    // Index curls to meet thumb on pinch; middle/ring/little curl on grasp
    make_finger(kJointIndexMeta,  -0.024f, 0.98f, std::max(p * 0.72f, g * 0.95f));
    make_finger(kJointMiddleMeta, -0.005f, 1.06f, g * 1.02f + p * 0.18f);
    make_finger(kJointRingMeta,    0.014f, 0.98f, g * 1.05f + p * 0.22f);
    make_finger(kJointLittleMeta,  0.032f, 0.80f, g * 1.05f + p * 0.25f);
}

} // namespace warlok::xr
