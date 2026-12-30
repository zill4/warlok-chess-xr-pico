#pragma once

#include "xr/hand_filter.h"
#include "xr/xr_session.h"
#include "render/vk_context.h"

#include <string>

struct SDL_Window;

namespace warlok::xr {

class DesktopXrSession : public IXrSession {
public:
    DesktopXrSession() = default;
    ~DesktopXrSession() override;

    bool init(render::VkContext& vk_ctx, uint32_t width = 1280, uint32_t height = 720, bool hidden = false);
    void shutdown();

    bool begin_frame(XrFrameInput& out_input) override;
    bool submit_and_end_frame(render::Renderer& renderer, const std::string& screenshot_path = {}) override;
    void trigger_haptic(int hand, float amplitude, float duration_ms) override;
    void set_passthrough(bool enabled) override { passthrough_ = enabled; }
    void recenter() override;
    // The preview has no room, so its "tracking space" is the world until a placement moves the seat: then the camera moves
    // against the table as a head does on a headset (the table stands still in the world).
    void set_seat(const SeatTransform& seat) override;
    SeatDesk keep_seat_as_desk() override { return seat_keep(seat_, glm::inverse(seat_.turn()) * (head_pos_ - seat_.shift)); }
    void set_refresh_rate(float hz) override { refresh_hz_ = hz; }
    void adjust_eye_height(float delta_m) override { head_pos_.y = std::clamp(head_pos_.y + delta_m, 0.90f, 1.65f); }
    void request_quit() override { quit_requested_ = true; }

    uint32_t eye_width() const override { return width_; }
    uint32_t eye_height() const override { return height_; }
    uint32_t eye_count() const override { return 1; }
    VkFormat color_format() const override { return vk_ctx_ ? vk_ctx_->swapchain_format() : VK_FORMAT_B8G8R8A8_SRGB; }

    // Camera preset helpers for desktop preview & side-by-side capture
    void set_camera_pose(const glm::vec3& pos, float yaw_deg, float pitch_deg);
    void set_override_hand(int hand, bool active, const glm::vec3& pos, const glm::vec3& aim_dir, bool pinch, bool grasp);

private:
    render::VkContext* vk_ctx_ = nullptr;
    SDL_Window* window_ = nullptr;
    uint32_t width_ = 1280;
    uint32_t height_ = 720;
    float refresh_hz_ = 72.0f;
    bool passthrough_ = false;
    bool initialized_ = false;
    bool quit_requested_ = false;

    // Seated XR camera defaults matching XR_Tabletop (SeatDistCm=46, SeatEyeCm=125, TableY=76cm)
    glm::vec3 head_pos_{0.0f, 1.25f, 0.46f};
    float yaw_deg_ = 0.0f;
    SeatTransform seat_{};
    float pitch_deg_ = -35.0f;

    float mouse_x_ = 640.0f;
    float mouse_y_ = 360.0f;
    bool mouse_left_ = false;
    bool mouse_right_ = false;
    bool mouse_middle_ = false;
    bool prev_left_ = false;
    bool prev_right_ = false;
    double last_tick_sec_ = 0.0;

    HandTrackerFilter filters_[2]{};

    struct HandOverride {
        bool active = false;
        glm::vec3 pos{0.0f};
        glm::vec3 aim_dir{0.0f, 0.0f, -1.0f};
        bool pinch = false;
        bool grasp = false;
    };
    HandOverride overrides_[2]{};
};

} // namespace warlok::xr
