#pragma once

#include "xr/xr_session.h"

#include <array>

namespace warlok::xr {

// 1-Euro adaptive low-pass filters (Casiez et al.), as Unreal's (WarlokXRGhostHands.cpp FOneEuro3 / FOneEuroQ), in metres.
struct OneEuroVec3 {
    glm::vec3 x{ 0.0f }, dx{ 0.0f };
    bool ok = false;
    void reset() { ok = false; }
    glm::vec3 step(const glm::vec3& v, float dt, float min_cut, float beta, float d_cut);
};
struct OneEuroQuat {
    glm::quat q{ 1.0f, 0.0f, 0.0f, 0.0f };
    glm::vec3 w{ 0.0f };
    bool ok = false;
    void reset() { ok = false; }
    glm::quat step(const glm::quat& v, float dt, float min_cut, float beta, float d_cut);
};

// The 26 joints' filter: Unreal's FHandFilter (WarlokXRGhostHands.cpp:147-283, the Heavenly Hollow tuning), in metres. The
// hand's rigid frame (wrist, metacarpals, knuckles) is smoothed as one pose, the fingers in that frame, so a fast hand doesn't
// smear its fingers. A frame whose skeleton isn't a hand, or that jumps over 15 cm, is ridden out like a dropout: the hand
// coasts on its velocity (at most 2.5 cm) for 0.4 s, then lets go; found again, it blends back in 60-350 ms. Playtest 27
// (Justin: hands not shown, frozen, in the wrong place): the port had a 1.6 Hz filter that barely let go (beta 0.025 for
// Unreal's 30) and a jump check that froze a hand for good.
class JointFilter {
public:
    enum class State { None, Tracked, Coasting };
    void reset();
    // raw: the joints this frame in metres (nullptr when lost); true while there's a hand to show (tracked or coasting).
    bool step(const std::array<glm::vec3, kHandJointCount>* raw, const std::array<float, kHandJointCount>& raw_radii, float dt,
              float grace_sec = 0.40f);
    const std::array<glm::vec3, kHandJointCount>& pos() const { return out_pos_; }
    const std::array<float, kHandJointCount>& radii() const { return out_radii_; }
    State state() const { return state_; }
    float track_alpha() const { return track_alpha_; }
    float lost_for() const { return state_ == State::Coasting ? lost_for_ : 0.0f; }   // seconds since the joints were last seen
    int glitches = 0;         // frames ridden out as a jump or a bad skeleton, since the last hand trace line
    int spikes = 0;           // one-sample jumps of 3 to 15 cm that came straight back, since the headset log's last minute line

private:
    void build_out(const glm::vec3& at, const glm::quat& rot, const std::array<glm::vec3, kHandJointCount>& local);
    State state_ = State::None;
    std::array<glm::vec3, kHandJointCount> out_pos_{};
    std::array<float, kHandJointCount> out_radii_{};
    OneEuroVec3 root_f_;
    OneEuroQuat rot_f_;
    std::array<OneEuroVec3, kHandJointCount> local_f_{};
    glm::vec3 frame_p_{ 0.0f };
    glm::quat frame_q_{ 1.0f, 0.0f, 0.0f, 0.0f };
    std::array<glm::vec3, kHandJointCount> shown_local_{};
    glm::vec3 off_p_{ 0.0f };
    glm::quat off_q_{ 1.0f, 0.0f, 0.0f, 0.0f };
    std::array<glm::vec3, kHandJointCount> off_l_{};
    float blend_t_ = 0.0f, blend_len_ = 0.0f;
    glm::vec3 coast_p_{ 0.0f };
    glm::quat coast_q_{ 1.0f, 0.0f, 0.0f, 0.0f };
    glm::vec3 coast_vel_{ 0.0f }, vel_{ 0.0f }, prev_p_{ 0.0f }, real_p_{ 0.0f };
    bool prev_ok_ = false, radii_model_ = false;
    glm::vec3 spk_last_{ 0.0f }, spk_anchor_{ 0.0f };   // the spike count's last tip and where an excursion left from
    float spk_out_ = 0.0f;
    int spk_left_ = 0;
    bool spk_have_ = false;
    float lost_for_ = 0.0f, track_alpha_ = 0.0f;
};

// Per hand: the joints' filter, then the palm, the pinch and the fist read from the joints (Heavenly Hollow's and Unreal's
// way; see hand_filter.cpp), pressed and let go with hysteresis and a hold.
class HandTrackerFilter {
public:
    void reset();
    // The world moved under the hand (the seat taken, a recenter): start the joints afresh, keep the pinch's state.
    void reanchor() { joints_.reset(); }

    void update(HandState& io_hand,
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
                bool right_hand = true,
                bool value_gestures = false,   // the desktop preview's hands: the pinch and fist are the values given (the mouse)
                bool controller = false);      // no hand: a controller's trigger and squeeze

    JointFilter joints_;

private:
    bool prev_pinch_ = false;
    bool prev_grasp_ = false;
    float pinch_release_hold_ = 0.0f;
    float grasp_release_hold_ = 0.0f;
};

// Synthesizes a clean anatomical 26-joint hand pose given palm/wrist, aim direction,
// pinch amount [0..1], and grasp amount [0..1] (used for Desktop XR Preview & HandSim).
void synthesize_hand_joints(int hand_idx,
                            const glm::vec3& wrist_pos,
                            const glm::quat& wrist_rot,
                            float pinch_01,
                            float grasp_01,
                            std::array<glm::vec3, kHandJointCount>& out_joints,
                            std::array<float, kHandJointCount>& out_radii);

} // namespace warlok::xr
