#include "game/telemetry.h"
#include "core/log.h"

namespace warlok::game {

XrTelemetry::~XrTelemetry() {
    stop_csv();
}

void XrTelemetry::start_csv(const std::string& path) {
    stop_csv();
    csv_ = std::fopen(path.c_str(), "w");
    if (csv_) {
        std::fprintf(csv_, "frame,dt_ms,fps,gpu_ms,draws,tris,skinned_joints,phase\n");
    }
}

void XrTelemetry::stop_csv() {
    if (csv_) {
        std::fclose(csv_);
        csv_ = nullptr;
    }
}

void XrTelemetry::record_frame(float dt_sec,
                               const render::RenderStats& rstats,
                               const char* phase_name,
                               int left_tracked,
                               int right_tracked,
                               bool passthrough) {
    ++total_frames_;
    const float dt_ms = dt_sec * 1000.0f;
    // A slow frame: at most one line a second, with how many came since (a 30 fps stretch wrote 30 lines a second).
    hitch_quiet_ -= dt_sec;
    if (dt_ms > 22.0f && total_frames_ > 5) {
        ++hitch_count_;
        ++hitch_unlogged_;
        if (hitch_quiet_ <= 0.0f) {
            WARLOK_LOG_WARN("WARLOK_XR_HITCH dt=%.2fms gpu=%.2fms draws=%u phase=%s (%llu slow frames this second)",
                            dt_ms, rstats.gpu_frame_ms, rstats.draw_calls, phase_name, static_cast<unsigned long long>(hitch_unlogged_));
            hitch_unlogged_ = 0;
            hitch_quiet_ = 1.0f;
        }
    }

    if (csv_) {
        const float fps = (dt_sec > 1e-4f) ? (1.0f / dt_sec) : 0.0f;
        std::fprintf(csv_, "%llu,%.3f,%.2f,%.3f,%u,%u,%u,%s\n",
                     static_cast<unsigned long long>(total_frames_),
                     dt_ms, fps, rstats.gpu_frame_ms,
                     rstats.draw_calls, rstats.triangles, rstats.skinned_joints, phase_name);
    }

    window_sec_ += dt_sec;
    window_frames_++;
    window_gpu_ms_ += rstats.gpu_frame_ms;

    if (window_sec_ >= 5.0) {
        const float avg_dt = static_cast<float>((window_sec_ / window_frames_) * 1000.0);
        avg_fps_ = static_cast<float>(window_frames_ / window_sec_);
        avg_gpu_ms_ = static_cast<float>(window_gpu_ms_ / window_frames_);
        WARLOK_LOG_INFO("XR tick dt=%.2fms fps=%.1f gpu=%.2fms draws=%u tris=%u phase=%s hands=%d/%d passthrough=%d hitches=%llu",
                        avg_dt, avg_fps_, avg_gpu_ms_, rstats.draw_calls, rstats.triangles,
                        phase_name, left_tracked, right_tracked,
                        passthrough ? 1 : 0, static_cast<unsigned long long>(hitch_count_));
        window_sec_ = 0.0;
        window_frames_ = 0;
        window_gpu_ms_ = 0.0;
    }
}

} // namespace warlok::game
