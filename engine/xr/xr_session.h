#pragma once

#include "xr/seat.h"
#include "render/renderer.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <string>

namespace warlok::xr {

constexpr int kHandLeft = 0;
constexpr int kHandRight = 1;
constexpr int kHandJointCount = 26;

// Matches OpenXR XR_EXT_hand_tracking XrHandJointEXT indices 0..25
enum HandJoint : int {
    kJointPalm = 0,
    kJointWrist = 1,
    kJointThumbMeta = 2,
    kJointThumbProx = 3,
    kJointThumbDist = 4,
    kJointThumbTip = 5,
    kJointIndexMeta = 6,
    kJointIndexProx = 7,
    kJointIndexInter = 8,
    kJointIndexDist = 9,
    kJointIndexTip = 10,
    kJointMiddleMeta = 11,
    kJointMiddleProx = 12,
    kJointMiddleInter = 13,
    kJointMiddleDist = 14,
    kJointMiddleTip = 15,
    kJointRingMeta = 16,
    kJointRingProx = 17,
    kJointRingInter = 18,
    kJointRingDist = 19,
    kJointRingTip = 20,
    kJointLittleMeta = 21,
    kJointLittleProx = 22,
    kJointLittleInter = 23,
    kJointLittleDist = 24,
    kJointLittleTip = 25,
};

struct HandState {
    bool tracked = false;
    bool joints_valid = false;
    bool joints_held = false;     // the joints are the last tracked shape carried by the grip (the runtime lost them)
    bool joints_posed = false;    // no joints from the runtime (a controller, or none lately): `joints` is a hand posed from the
                                  // grip and the pinch / grasp values, for drawing only (the game still treats it as a controller)
    bool is_hand_tracking = true; // false = tracked controller
    float lost_sec = 0.0f;        // the tracker hasn't seen this bare hand for this long and it is being ridden out on its
                                  // last pose (xr/hand_filter.h, 0.4 s at most); 0: seen this frame

    glm::vec3 aim_origin{0.0f};
    glm::vec3 aim_dir{0.0f, 0.0f, -1.0f};
    glm::vec3 palm_pos{0.0f};
    glm::quat palm_rot{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 pinch_pos{0.0f};
    glm::vec3 index_tip{0.0f};
    glm::vec3 thumb_tip{0.0f};
    glm::vec3 wrist_pos{0.0f};
    glm::vec3 hand_dir{0.0f, 0.0f, -1.0f};

    float pinch_strength = 0.0f;  // 0..1
    float grasp_strength = 0.0f;  // 0..1
    bool pinch_down = false;
    bool pinch_pressed = false;
    bool pinch_released = false;
    bool grasp_down = false;
    bool grasp_pressed = false;
    bool grasp_released = false;
    // On the frame a pinch / fist is let go: how long ago it really opened. The filter waits that long under the off threshold
    // before it lets go (0.08 s for a pinch, 0.12 s for a fist, on a bare hand; 0 for a controller), so a quick tap's timing
    // can leave it out.
    float pinch_released_lag = 0.0f, grasp_released_lag = 0.0f;
    bool menu_pressed = false;    // Left-hand system/palm menu or Tab
    bool secondary_pressed = false; // a controller's B (right) or Y (left): IA_XR_TogglePosition (Tools/setup_xr_content.py:31)
    bool primary_pressed = false;   // a controller's A (right) or X (left): IA_XR_EndTurn (Tools/setup_xr_content.py:29)

    std::array<glm::vec3, kHandJointCount> joints{};
    std::array<float, kHandJointCount> radii{};
};

struct HeadPose {
    glm::vec3 pos{0.0f, 1.25f, 0.46f};
    glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 forward{0.0f, -0.55f, -0.83f};
    glm::vec3 right{1.0f, 0.0f, 0.0f};
    glm::vec3 up{0.0f, 1.0f, 0.0f};
};

struct XrFrameInput {
    bool should_render = false;
    bool session_running = true;
    bool quit_requested = false;
    double time_sec = 0.0;
    float dt = 1.0f / 72.0f;
    float refresh_rate_hz = 72.0f;
    bool passthrough_available = false;
    bool passthrough_active = false;
    bool seated_now = false;   // the headset seated the player this frame (once a session, xr/seat.h), or it is back on a
                               // head / in front and the head has settled: what was placed from the eye is placed again
    bool head_settling = false; // the headset just came back and the head's pose is not trusted yet (xr/seat.h HeadSettle,
                               // 1.4 to 2.5 s): nothing is placed or refitted from the eye meanwhile
    // The game has input focus (OpenXR FOCUSED): false while the system menu, a dialog or the boundary has it, and the hands
    // are then not read. And whether the headset is on a head (XR_EXT_user_presence). Either false: the game pauses.
    bool focused = true;
    bool user_present = true;
    // The seat this frame's poses went through (the eye-height setting folded into its height), and the head before it, in
    // tracking space (the real floor, the runtime's own directions). Table placement works there, as Unreal's does: the
    // table stands still in the world and placing it moves the seat (AWarlokXRPawn::GetSeat / SetSeat).
    // seat.point(raw_head_pos) is head.pos.
    SeatTransform seat;
    glm::vec3 raw_head_pos{0.0f};
    glm::quat raw_head_rot{1.0f, 0.0f, 0.0f, 0.0f};
    bool seat_valid = false;
    // The desktop preview's mouse pointer: a ray from each hand that hovers and presses pages (Unreal's lasers, which a
    // headset never has: warlok.XR.Lasers 0, WarlokXRPlayerController.cpp:538-541). False on a headset: pages are pressed
    // by a fingertip or a controller's tip only.
    bool pointer_rays = false;
    std::string runtime_name;

    render::FrameCamera camera;
    HeadPose head;
    HandState hands[2];

    // Desktop preview shortcut keys (also usable in automated tests)
    int quick_card_slot = -1; // keys 1..7
    bool key_end_turn = false;
    bool key_pause = false;
    bool key_recenter = false;
    bool key_screenshot = false;
    bool key_toggle_passthrough = false;
    bool key_toggle_placement = false;
    bool key_cycle_table_view = false;
    float scroll_delta = 0.0f;
};

class IXrSession {
public:
    virtual ~IXrSession() = default;

    virtual bool begin_frame(XrFrameInput& out_input) = 0;
    virtual bool submit_and_end_frame(render::Renderer& renderer, const std::string& screenshot_path = {}) = 0;
    virtual void trigger_haptic(int hand, float amplitude, float duration_ms) = 0;
    virtual void set_passthrough(bool enabled) = 0;
    virtual void set_foveation_level(int level) { (void)level; }   // 0 none .. 3 high (XR_FB_foveation); headsets only
    virtual int foveation_level() const { return 0; }
    // The eye's height again, the table where it stands (Unreal's RefitHeight). False without a seat or a head pose.
    virtual bool refit_height() { return false; }
    // Table placement (AWarlokXRPawn::SetSeat): the map from tracking space to the world, as XrFrameInput::seat gives it,
    // set outright. The game eases it.
    virtual void set_seat(const SeatTransform& seat) { (void)seat; }
    // KEEP (AWarlokXRPawn::KeepSeatAsMine): the seat as it is now becomes the player's own table, returned for saving.
    virtual SeatDesk keep_seat_as_desk() { return {}; }
    // The player's own table (AWarlokXRPawn::SetDesk): every later seat and height refit goes by it. felt 0 forgets it.
    virtual void set_desk(const SeatDesk& desk) { (void)desk; }
    virtual void register_worker_thread() {}   // call on a worker thread of ours: tells the runtime it is application work
    virtual void trace_hands(float seconds) { (void)seconds; }   // log what the runtime gives for each hand, once a second
    virtual void recenter() = 0;
    virtual void set_refresh_rate(float hz) = 0;
    virtual void adjust_eye_height(float delta_m) { (void)delta_m; }
    virtual void set_hand_tracking_allowed(bool allowed) { (void)allowed; }
    virtual void request_quit() {}
    virtual uint32_t eye_width() const = 0;
    virtual uint32_t eye_height() const = 0;
    virtual uint32_t eye_count() const = 0;
    virtual VkFormat color_format() const = 0;
};

} // namespace warlok::xr
