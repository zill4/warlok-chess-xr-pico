#pragma once

#include "xr/hand_filter.h"
#include "xr/seat.h"
#include "xr/xr_session.h"
#include "render/vk_context.h"

#if defined(__ANDROID__)
#include <jni.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#if defined(WARLOK_PICO_OPENXR_SDK)
#include <openxr/openxr_pico.h>
#endif
#endif

#include <string>
#include <vector>

namespace warlok::xr {

// Native Khronos OpenXR 1.0/1.1 + Vulkan 1.3 Multiview session for Android arm64
// (Galaxy XR / Android XR + PICO 4 Ultra in one unified binary).
class OpenXrSession : public IXrSession {
public:
    OpenXrSession() = default;
    ~OpenXrSession() override;

#if defined(__ANDROID__)
    bool init_android(JavaVM* vm, jobject activity, render::VkContext& vk_ctx);
#endif
    void shutdown();

    bool begin_frame(XrFrameInput& out_input) override;
    bool submit_and_end_frame(render::Renderer& renderer, const std::string& screenshot_path = {}) override;
    void trigger_haptic(int hand, float amplitude, float duration_ms) override;
    void set_passthrough(bool enabled) override;
    void set_foveation_level(int level) override;
    void trace_hands(float seconds) override;
#if defined(__ANDROID__)
    void register_worker_thread() override;
    bool refit_height() override;
    void set_seat(const SeatTransform& seat) override { seat_ = seat; seat_.shift.y -= eye_height_bias_m_; }
    SeatDesk keep_seat_as_desk() override { desk_ = seat_keep(seat_, last_raw_head_); return desk_; }
    void set_desk(const SeatDesk& desk) override { desk_ = desk; }
#endif
    int foveation_level() const override { return foveation_level_; }
    bool fragment_density_map() const { return swapchain_fdm_; }
    // The eye images in the subsampled layout (PICO's recommended one for Vulkan foveation; WARLOK_XR_FOVEATION subsampled in
    // the log). Call before init_android, which makes the swapchain: allowed is the settings' FoveationSubsampled, eye_samples
    // the MSAA the renderer will be given (its own attachments must be subsampled images too, and the device is asked first).
    void set_foveation_subsampled(bool allowed, VkSampleCountFlagBits eye_samples) { subsampled_allowed_ = allowed; eye_samples_ = eye_samples; }
    // True when the swapchain was made that way: tell Renderer::set_fragment_density_map.
    bool foveation_subsampled() const { return swapchain_subsampled_; }
    void recenter() override;
    void set_refresh_rate(float hz) override;
    void adjust_eye_height(float delta_m) override;
    void set_hand_tracking_allowed(bool allowed) override;
    void request_quit() override { quit_requested_ = true; }

    uint32_t eye_width() const override { return eye_w_; }
    uint32_t eye_height() const override { return eye_h_; }
    uint32_t eye_count() const override { return 2; }
    VkFormat color_format() const override { return color_fmt_; }

private:
    uint32_t eye_w_ = 1920;
    uint32_t eye_h_ = 1920;
    VkFormat color_fmt_ = VK_FORMAT_R8G8B8A8_SRGB;
    bool quit_requested_ = false;
    bool swapchain_fdm_ = false;          // the swapchain came with density maps: the main pass takes them
    bool swapchain_subsampled_ = false;   // ... and its images are subsampled ones (XR_META_vulkan_swapchain_create_info)
    bool subsampled_allowed_ = true;      // set_foveation_subsampled: the off switch
    VkSampleCountFlagBits eye_samples_ = VK_SAMPLE_COUNT_2_BIT;
    int foveation_level_ = 0;

#if defined(__ANDROID__)
    bool poll_events(bool& quit_requested);
    bool create_actions();
    bool create_swapchain();
    void update_hands(XrTime predicted_time, float dt, HandState out_hands[2]);
    void apply_runtime_hints();

    render::VkContext* vk_ctx_ = nullptr;
    XrInstance xr_instance_ = XR_NULL_HANDLE;
    XrSystemId xr_system_ = XR_NULL_SYSTEM_ID;
    XrSession xr_session_ = XR_NULL_HANDLE;
    XrSessionState session_state_ = XR_SESSION_STATE_UNKNOWN;
    bool session_running_ = false;
    bool frame_begun_ = false;

    XrSpace app_space_ = XR_NULL_HANDLE;
    XrSpace view_space_ = XR_NULL_HANDLE;
    XrSwapchain swapchain_ = XR_NULL_HANDLE;
    std::vector<VkImage> sc_images_;
    std::vector<VkImageView> sc_views_;
    uint32_t acquired_idx_ = 0;
    bool image_acquired_ = false;

    XrFrameState frame_state_{ XR_TYPE_FRAME_STATE };
    XrView views_[2]{ {XR_TYPE_VIEW}, {XR_TYPE_VIEW} };
    XrCompositionLayerProjectionView proj_views_[2]{};

    // Extensions
    bool has_hand_tracking_ = false;
    bool has_hand_interaction_ = false;
    bool has_palm_pose_ = false;
    bool has_bd_controller_ = false;
    bool fdm_device_ok_ = false;          // VK_EXT_fragment_density_map's features, non-subsampled images included
    bool has_vk_swapchain_ci_ = false;    // XR_META_vulkan_swapchain_create_info
    // The runtime's own frame counters, where it offers them (XR_META_performance_metrics): asked for every 5 s and logged
    // as WARLOK_XR_METRICS (log_runtime_metrics). PICO's runtimes don't list the extension today; a runtime that does
    // says what its compositor measured (frame rate, CPU and GPU time, drops), which the app's own timers can't.
    bool has_perf_metrics_ = false;
    std::vector<XrPath> perf_metric_paths_;
    std::vector<std::string> perf_metric_names_;
    double perf_metrics_next_sec_ = 0.0;
    void start_runtime_metrics();
    void log_runtime_metrics(double now_sec);
    bool subsampled_device_ok_ = false;   // the device and the runtime's extensions allow subsampled two-layer eye images
    std::string subsampled_note_;         // why not, or the device's limits it was checked against: for the log
    std::vector<VkImageView> fdm_views_;   // XR_BD_controller_interaction: PICO 4 / 4 Ultra controllers
    bool has_refresh_rate_ = false;
    bool has_perf_settings_ = false;       // XR_EXT_performance_settings
    bool has_thread_settings_ = false;     // XR_KHR_android_thread_settings
    bool has_local_floor_ = false;         // XR_EXT_local_floor
    bool has_bd_ultra_controller_ = false; // XR_BD_ultra_controller_interaction (PICO's newer controller)
    bool has_user_presence_ = false;       // XR_EXT_user_presence
    bool user_present_ = true;             // the headset is on a head (XR_EXT_user_presence; true without it)
    bool has_foveation_ = false;
    bool has_passthrough_ = false;
    bool passthrough_on_ = false;
    bool hand_tracking_allowed_ = false;
    float refresh_hz_ = 72.0f;
    std::string runtime_name_;
    // The seat (xr/seat.h): tracking space -> the game's world. Taken once a session 0.6 s after the head has a pose
    // (WarlokXRPlayerController.cpp:1652-1660), again on RECENTER VIEW (facing the board) and on a system recenter.
    SeatTransform seat_{};
    SeatDesk desk_{};   // the player's own table, when one is kept (set_desk)
    glm::vec3 last_raw_head_{0.0f, 1.2f, 0.0f};   // the head in tracking space, this frame
    bool seated_ = false;
    float seat_wait_ = 0.0f;
    bool space_change_pending_ = false;
    // The headset is back (in front again, or on a head again): the game re-places what it put at the old eye, once the
    // head has settled (xr/seat.h HeadSettle: PICO's warm resume gives a stale height for about 0.8 s). A system recenter
    // that lands inside that window seats from the settled head too.
    HeadSettle head_settle_;
    bool reseat_at_settle_ = false;
    XrTime space_change_time_ = 0;
    XrReferenceSpaceType app_space_type_ = XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR;
    void take_seat(const glm::vec3& head_pos, const glm::quat& head_rot, SeatYaw mode, const char* why);
    glm::vec3 to_world(const glm::vec3& p) const { return seat_.point(p) + glm::vec3(0.0f, eye_height_bias_m_, 0.0f); }
    float eye_height_bias_m_ = 0.0f;
    // The hand trace (playtest 27, Justin: hands not shown, frozen, in the wrong place, pinch doing nothing): once a second
    // for the first two minutes of a launch, and on warlok.XR.HandTrace, what the runtime gives for each hand.
    float hand_trace_t_ = 0.0f, hand_trace_left_ = 120.0f;
    glm::vec3 head_world_{ 0.0f, 1.25f, 0.46f };   // this frame's head, for the hands
    bool controller_in_hand_[2]{ false, false };   // the hand's interaction profile is a controller's: its joints aren't a bare hand's
    int hand_src_[2]{ -1, -1 };   // what each hand is drawn from, for the log: 1 joints, 2 held, 3 posed, 0 none
    double hand_lost_at_[2] = { 0.0, 0.0 };   // when each hand's joints were last lost (the ride-out began)
    int hand_rode_out_[2] = { 0, 0 }, hand_let_go_[2] = { 0, 0 };   // losses ridden out, and losses past the 0.4 s grace
    // The headset log's minute line for each hand (WARLOK_XR_HANDREACH; docs/XR_RELEASE_GOAL.md decisions 9 and 11): seconds
    // tracked and losses by the palm's distance from the eye (under 40, 40-50, 50-60, 60-70, 70+ cm), and one-sample jumps.
    static constexpr int kReachBins = 5;
    float reach_tracked_s_[2][kReachBins] = {};
    int reach_losses_[2][kReachBins] = {};
    float reach_line_t_ = 0.0f;
    int reach_bin(const glm::vec3& palm) const;
    struct HandRaw { bool active = false; int valid = 0; bool aim = false, grip = false; float pinch = 0.0f, grasp = 0.0f; XrResult locate = XR_SUCCESS; } hand_raw_[2];
    XrTime prev_predicted_time_ = 0;

    // Hand tracking
    XrHandTrackerEXT hand_trackers_[2]{ XR_NULL_HANDLE, XR_NULL_HANDLE };
    PFN_xrCreateHandTrackerEXT pfnCreateHandTrackerEXT_ = nullptr;
    PFN_xrDestroyHandTrackerEXT pfnDestroyHandTrackerEXT_ = nullptr;
    PFN_xrLocateHandJointsEXT pfnLocateHandJointsEXT_ = nullptr;
    PFN_xrRequestDisplayRefreshRateFB pfnRequestDisplayRefreshRateFB_ = nullptr;
    PFN_xrGetDisplayRefreshRateFB pfnGetDisplayRefreshRateFB_ = nullptr;
    PFN_xrCreateFoveationProfileFB pfnCreateFoveationProfileFB_ = nullptr;
    PFN_xrDestroyFoveationProfileFB pfnDestroyFoveationProfileFB_ = nullptr;
    PFN_xrUpdateSwapchainFB pfnUpdateSwapchainFB_ = nullptr;

    // OpenXR Action Set (works across XR_EXT_hand_interaction, PICO 4, Touch, Simple)
    XrActionSet action_set_ = XR_NULL_HANDLE;
    XrPath hand_paths_[2]{ XR_NULL_PATH, XR_NULL_PATH };
    XrAction act_aim_pose_ = XR_NULL_HANDLE;
    XrAction act_grip_pose_ = XR_NULL_HANDLE;
    XrAction act_pinch_ = XR_NULL_HANDLE;
    XrAction act_grasp_ = XR_NULL_HANDLE;
    XrAction act_menu_ = XR_NULL_HANDLE;
    XrAction act_secondary_ = XR_NULL_HANDLE;
    XrAction act_primary_ = XR_NULL_HANDLE;
    XrAction act_haptic_ = XR_NULL_HANDLE;
    XrSpace aim_spaces_[2]{ XR_NULL_HANDLE, XR_NULL_HANDLE };
    XrSpace grip_spaces_[2]{ XR_NULL_HANDLE, XR_NULL_HANDLE };

    HandTrackerFilter hand_filters_[2]{};
    VkInstance vk_inst_ = VK_NULL_HANDLE;
    VkPhysicalDevice vk_phys_ = VK_NULL_HANDLE;
    VkDevice vk_dev_ = VK_NULL_HANDLE;
#endif
};

} // namespace warlok::xr
