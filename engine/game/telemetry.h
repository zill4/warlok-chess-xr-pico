#pragma once

#include "render/renderer.h"

#include <cstdio>
#include <string>

namespace warlok::game {

// Exact 5-second XR tick heartbeat + hitch log + optional CSV frame profiler
// matching docs/XR_PERF_BUDGET.md and Tools/xr_frames.py.
class XrTelemetry {
public:
    ~XrTelemetry();

    void start_csv(const std::string& path);
    void stop_csv();

    void record_frame(float dt_sec,
                      const render::RenderStats& rstats,
                      const char* phase_name,
                      int left_tracked,   // 0 none, 1 a ray only, 2 finger joints
                      int right_tracked,
                      bool passthrough);

    float avg_fps() const { return avg_fps_; }
    float avg_gpu_ms() const { return avg_gpu_ms_; }
    uint64_t total_frames() const { return total_frames_; }
    uint64_t hitch_count() const { return hitch_count_; }

private:
    double window_sec_ = 0.0;
    uint32_t window_frames_ = 0;
    double window_gpu_ms_ = 0.0;
    float avg_fps_ = 72.0f;
    float avg_gpu_ms_ = 0.0f;
    uint64_t total_frames_ = 0;
    uint64_t hitch_count_ = 0;
    uint64_t hitch_unlogged_ = 0;
    float hitch_quiet_ = 0.0f;
    FILE* csv_ = nullptr;
};

} // namespace warlok::game
