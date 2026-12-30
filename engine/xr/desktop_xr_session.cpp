#include "xr/desktop_xr_session.h"
#include "core/log.h"

#if !defined(__ANDROID__)
#include <SDL3/SDL.h>
#endif

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace warlok::xr {

DesktopXrSession::~DesktopXrSession() {
    shutdown();
}

bool DesktopXrSession::init(render::VkContext& vk_ctx, uint32_t width, uint32_t height, bool hidden) {
#if defined(__ANDROID__)
    (void)vk_ctx; (void)width; (void)height; (void)hidden;
    return false;
#else
    vk_ctx_ = &vk_ctx;
    width_ = width;
    height_ = height;

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        WARLOK_LOG_ERROR("SDL_Init failed: %s", SDL_GetError());
        return false;
    }

    SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (hidden) flags |= SDL_WINDOW_HIDDEN;

    window_ = SDL_CreateWindow("Warlok Chess XR — Desktop Preview",
                               static_cast<int>(width), static_cast<int>(height), flags);
    if (!window_) {
        WARLOK_LOG_ERROR("SDL_CreateWindow failed: %s", SDL_GetError());
        return false;
    }

    if (!vk_ctx_->init_desktop(window_, false)) {
        WARLOK_LOG_ERROR("VkContext::init_desktop failed");
        return false;
    }
    width_ = vk_ctx_->swapchain_extent().width;
    height_ = vk_ctx_->swapchain_extent().height;
    last_tick_sec_ = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
    initialized_ = true;
    recenter();
    WARLOK_LOG_INFO("DesktopXrSession ready (%ux%u, hidden=%d)", width_, height_, hidden ? 1 : 0);
    return true;
#endif
}

void DesktopXrSession::shutdown() {
#if !defined(__ANDROID__)
    if (!initialized_) return;
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    SDL_Quit();
    initialized_ = false;
#endif
}

// Unreal's desk preview seat (AWarlokXRPawn::ApplyDeskCamera, -WarlokXRDesk): eye 125 cm over the floor, 55 cm behind
// the board's near edge (a 40 cm board: 0.75 m from its centre), pitched down at the board (-33.2 deg in its log),
// horizontal FOV 90 (warlok.XR.DeskFOV). The parity sheets compare frames from exactly this camera.
void DesktopXrSession::recenter() {
    head_pos_ = {0.0f, 1.25f, 0.75f};
    yaw_deg_ = 0.0f;
    pitch_deg_ = -33.2f;
}

void DesktopXrSession::set_camera_pose(const glm::vec3& pos, float yaw_deg, float pitch_deg) {
    head_pos_ = pos;
    yaw_deg_ = yaw_deg;
    pitch_deg_ = pitch_deg;
}

void DesktopXrSession::set_override_hand(int hand, bool active, const glm::vec3& pos, const glm::vec3& aim_dir, bool pinch, bool grasp) {
    if (hand < 0 || hand > 1) return;
    overrides_[hand] = { active, pos, aim_dir, pinch, grasp };
}

void DesktopXrSession::trigger_haptic(int /*hand*/, float /*amplitude*/, float /*duration_ms*/) {
    // Desktop preview: no controller rumble
}

bool DesktopXrSession::begin_frame(XrFrameInput& out) {
#if defined(__ANDROID__)
    (void)out;
    return false;
#else
    out = {};
    out.runtime_name = "DesktopPreview-SDL3-Vulkan";
    out.refresh_rate_hz = refresh_hz_;
    out.passthrough_available = true;
    out.passthrough_active = passthrough_;

    const double now = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
    float dt = static_cast<float>(now - last_tick_sec_);
    if (dt <= 0.0f || dt > 0.1f) dt = 1.0f / 60.0f;
    last_tick_sec_ = now;
    out.time_sec = now;
    out.dt = dt;

    SDL_Event ev{};
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
            case SDL_EVENT_QUIT:
                out.quit_requested = true;
                break;
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
                int pw = 0, ph = 0;
                SDL_GetWindowSizeInPixels(window_, &pw, &ph);
                if (pw >= 64 && ph >= 64) {
                    vk_ctx_->create_desktop_swapchain(static_cast<uint32_t>(pw), static_cast<uint32_t>(ph));
                    width_ = vk_ctx_->swapchain_extent().width;
                    height_ = vk_ctx_->swapchain_extent().height;
                }
                break;
            }
            case SDL_EVENT_MOUSE_MOTION:
                if (mouse_right_) {
                    yaw_deg_ -= ev.motion.xrel * 0.22f;
                    pitch_deg_ = std::clamp(pitch_deg_ - ev.motion.yrel * 0.22f, -82.0f, 55.0f);
                }
                mouse_x_ = ev.motion.x;
                mouse_y_ = ev.motion.y;
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (ev.button.button == SDL_BUTTON_LEFT) mouse_left_ = true;
                if (ev.button.button == SDL_BUTTON_RIGHT) mouse_right_ = true;
                if (ev.button.button == SDL_BUTTON_MIDDLE) mouse_middle_ = true;
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (ev.button.button == SDL_BUTTON_LEFT) mouse_left_ = false;
                if (ev.button.button == SDL_BUTTON_RIGHT) mouse_right_ = false;
                if (ev.button.button == SDL_BUTTON_MIDDLE) mouse_middle_ = false;
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                out.scroll_delta += ev.wheel.y;
                break;
            case SDL_EVENT_KEY_DOWN:
                if (ev.key.repeat) break;
                switch (ev.key.key) {
                    case SDLK_ESCAPE:
                    case SDLK_TAB: out.key_pause = true; break;
                    case SDLK_SPACE: out.key_end_turn = true; break;
                    case SDLK_R: out.key_recenter = true; recenter(); break;
                    case SDLK_P: passthrough_ = !passthrough_; out.key_toggle_passthrough = true; break;
                    case SDLK_T: out.key_toggle_placement = true; break;
                    case SDLK_V: out.key_cycle_table_view = true; break;
                    case SDLK_F12: out.key_screenshot = true; break;
                    case SDLK_1: out.quick_card_slot = 0; break;
                    case SDLK_2: out.quick_card_slot = 1; break;
                    case SDLK_3: out.quick_card_slot = 2; break;
                    case SDLK_4: out.quick_card_slot = 3; break;
                    case SDLK_5: out.quick_card_slot = 4; break;
                    case SDLK_6: out.quick_card_slot = 5; break;
                    case SDLK_7: out.quick_card_slot = 6; break;
                    default: break;
                }
                break;
            default: break;
        }
    }

    // Smooth WASD + QE seated head lean
    const bool* keys = SDL_GetKeyboardState(nullptr);
    const float yaw_r = glm::radians(yaw_deg_);
    const float pitch_r = glm::radians(pitch_deg_);
    glm::vec3 fwd(
        -std::sin(yaw_r) * std::cos(pitch_r),
        std::sin(pitch_r),
        -std::cos(yaw_r) * std::cos(pitch_r)
    );
    fwd = glm::normalize(fwd);
    glm::vec3 flat_fwd = glm::normalize(glm::vec3(fwd.x, 0.0f, fwd.z));
    glm::vec3 right = glm::normalize(glm::cross(flat_fwd, glm::vec3(0, 1, 0)));
    glm::vec3 up = glm::normalize(glm::cross(right, fwd));

    const float move_spd = 0.55f * dt;
    if (keys[SDL_SCANCODE_W]) head_pos_ += flat_fwd * move_spd;
    if (keys[SDL_SCANCODE_S]) head_pos_ -= flat_fwd * move_spd;
    if (keys[SDL_SCANCODE_D]) head_pos_ += right * move_spd;
    if (keys[SDL_SCANCODE_A]) head_pos_ -= right * move_spd;
    if (keys[SDL_SCANCODE_E]) head_pos_.y += move_spd;
    if (keys[SDL_SCANCODE_Q]) head_pos_.y = std::max(0.85f, head_pos_.y - move_spd);

    out.head.pos = head_pos_;
    out.head.forward = fwd;
    out.head.right = right;
    out.head.up = up;
    out.head.rot = glm::quatLookAt(fwd, glm::vec3(0, 1, 0));
    out.seat = seat_;
    out.raw_head_pos = glm::inverse(seat_.turn()) * (head_pos_ - seat_.shift);
    out.raw_head_rot = glm::inverse(seat_.turn()) * out.head.rot;
    out.seat_valid = true;

    int win_w = 1280, win_h = 720;
    SDL_GetWindowSize(window_, &win_w, &win_h);
    const float aspect = static_cast<float>(std::max(width_, 1u)) / static_cast<float>(std::max(height_, 1u));
    // Horizontal FOV 90 like Unreal's desk camera, whatever the window's aspect.
    const float vfov = 2.0f * std::atan(std::tan(glm::radians(90.0f) * 0.5f) / std::max(aspect, 0.1f));
    glm::mat4 proj = glm::perspectiveRH_ZO(vfov, aspect, 0.03f, 40.0f);
    proj[1][1] *= -1.0f; // Vulkan Y-down clip space
    glm::mat4 view = glm::lookAt(head_pos_, head_pos_ + fwd, glm::vec3(0, 1, 0));

    out.camera.eye_count = 1;
    out.camera.view[0] = view;
    out.camera.proj[0] = proj;
    out.camera.eye_pos[0] = head_pos_;
    out.camera.time_sec = static_cast<float>(now);
    out.camera.clear_color = passthrough_ ? glm::vec4(0.11f, 0.12f, 0.14f, 1.0f)
                                          : glm::vec4(0.025f, 0.022f, 0.032f, 1.0f);

    // Unproject mouse cursor to 3D ray for synthesized right hand (and left hand resting near table edge)
    const float ndc_x = (2.0f * mouse_x_ / std::max(1, win_w)) - 1.0f;
    const float ndc_y = (2.0f * mouse_y_ / std::max(1, win_h)) - 1.0f;
    glm::mat4 inv_vp = glm::inverse(proj * view);
    glm::vec4 near_p = inv_vp * glm::vec4(ndc_x, ndc_y, 0.0f, 1.0f);
    glm::vec4 far_p  = inv_vp * glm::vec4(ndc_x, ndc_y, 1.0f, 1.0f);
    near_p /= near_p.w;
    far_p  /= far_p.w;
    glm::vec3 mouse_ray = glm::normalize(glm::vec3(far_p - near_p));

    // Intersect mouse ray with table hover plane (y = 0.84 m) so glass hand moves naturally over the table
    float t_plane = 0.42f;
    if (mouse_ray.y < -0.05f) {
        t_plane = std::clamp((0.84f - head_pos_.y) / mouse_ray.y, 0.25f, 0.72f);
    }
    glm::vec3 target_pt = head_pos_ + mouse_ray * t_plane;

    for (int h = 0; h < 2; ++h) {
        std::array<glm::vec3, kHandJointCount> raw_j{};
        std::array<float, kHandJointCount> raw_r{};
        glm::vec3 wrist{};
        glm::vec3 aim_dir = mouse_ray;
        float pinch_v = 0.0f;
        float grasp_v = 0.0f;

        if (overrides_[h].active) {
            wrist = overrides_[h].pos - glm::normalize(overrides_[h].aim_dir) * 0.10f;
            aim_dir = glm::normalize(overrides_[h].aim_dir);
            pinch_v = overrides_[h].pinch ? 1.0f : 0.0f;
            grasp_v = overrides_[h].grasp ? 1.0f : 0.0f;
        } else if (h == kHandRight) {
            // Keep right hand ergonomically offset from right shoulder so it never blocks center view
            const glm::vec3 shoulder_off = right * 0.24f + glm::vec3(0.0f, -0.34f, -0.22f);
            wrist = glm::mix(head_pos_ + shoulder_off, target_pt - aim_dir * 0.16f, (mouse_left_ || mouse_middle_) ? 0.85f : 0.28f);
            pinch_v = mouse_left_ ? 1.0f : 0.0f;
            grasp_v = mouse_middle_ ? 1.0f : 0.0f;
        } else {
            // Left hand poised naturally to left edge of table
            wrist = head_pos_ + right * (-0.30f) + glm::vec3(0.0f, -0.38f, -0.20f);
            aim_dir = glm::normalize(glm::vec3(-0.08f, 0.78f, -0.05f) - wrist);
            pinch_v = 0.0f;
            grasp_v = 0.0f;
        }

        glm::quat wrot = glm::quatLookAt(aim_dir, glm::vec3(0, 1, 0));
        synthesize_hand_joints(h, wrist, wrot, pinch_v, grasp_v, raw_j, raw_r);

        // Pass directly through the exact same HandTrackerFilter as headset OpenXR!
        const glm::vec3 aim_orig = (h == kHandRight && !overrides_[h].active) ? head_pos_ : raw_j[kJointIndexTip];
        filters_[h].update(out.hands[h], true, true, raw_j, raw_r, false,
                           raw_j[kJointPalm], wrot, pinch_v, grasp_v,
                           true, aim_orig, aim_dir, dt, h == kHandRight, true);
        out.hands[h].is_hand_tracking = true;
    }

    prev_left_ = mouse_left_;
    prev_right_ = mouse_right_;
    if (quit_requested_) out.quit_requested = true;
    out.should_render = !out.quit_requested;
    out.session_running = true;
    out.pointer_rays = true;   // the mouse is this preview's pointer (the play bot turns it off: it plays as a headset player)
    return true;
#endif
}

void DesktopXrSession::set_seat(const SeatTransform& seat) {
    // The head keeps its place in tracking space; the new seat puts it somewhere else in the world.
    const glm::vec3 raw = glm::inverse(seat_.turn()) * (head_pos_ - seat_.shift);
    head_pos_ = seat.point(raw);
    yaw_deg_ += glm::degrees(seat.yaw - seat_.yaw);
    seat_ = seat;
}

bool DesktopXrSession::submit_and_end_frame(render::Renderer& renderer, const std::string& screenshot_path) {
    if (!vk_ctx_) return false;
    const auto ext = vk_ctx_->swapchain_extent();
    if (ext.width != width_ || ext.height != height_) {
        width_ = ext.width;
        height_ = ext.height;
        renderer.resize(width_, height_);
    }
    if (!renderer.render_and_present_desktop(screenshot_path)) {
        vk_ctx_->create_desktop_swapchain(width_, height_);
        renderer.resize(vk_ctx_->swapchain_extent().width, vk_ctx_->swapchain_extent().height);
    }
    return true;
}

} // namespace warlok::xr
