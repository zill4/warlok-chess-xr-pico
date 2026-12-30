// The perf probe (warlok.PerfProbe): what each part of the frame costs on the headset, measured by leaving it out, one
// thing at a time, for 4 s each (1 s to settle, 3 s measured), and the runtime's foveation at each level. The rule is to
// measure first and fix what the measurement names (AGENTS.md, Justin 2026-11-15); this names it. Diagnostics only: the
// frame goes back to how it was when the probe ends, and nothing ships with any of it on.
//
// Start it with the console command "warlok.PerfProbe" (on a headset: pico-cli shell ... am broadcast ... --es cmd
// 'warlok.PerfProbe'), or by the play bot ("warlok.PlayBot start probe": at the title, then in a duel). Keep the head
// still, looking at the table, while it runs; the GPU time is the renderer's own timestamps.

#include "game/warlok_xr_game.h"

#include "core/log.h"

#include <algorithm>

namespace warlok::game {

namespace {

using R = render::Renderer;

struct ProbeCfg {
    const char* name;
    uint32_t hide;        // draw categories left out (bits of R::DrawCategory)
    bool skip_shadow;
    uint32_t shader;      // 1 no noise, 2 one shadow tap
    int fov;              // foveation level, -1 = as it was
};

constexpr uint32_t bit(uint32_t c) { return 1u << c; }

const ProbeCfg kCfgs[] = {
    { "baseline",             0, false, 0, -1 },
    { "no hall",              bit(R::kCatHall), false, 0, -1 },
    { "no table set",         bit(R::kCatSet), false, 0, -1 },
    { "no duel room",         bit(R::kCatRoom), false, 0, -1 },
    { "no board",             bit(R::kCatBoard), false, 0, -1 },
    { "no figures",           bit(R::kCatFigures), false, 0, -1 },
    { "no props",             bit(R::kCatProps), false, 0, -1 },
    { "no cards and signs",   bit(R::kCatCards), false, 0, -1 },
    { "no pages",             bit(R::kCatPanels), false, 0, -1 },
    { "no hands",             bit(R::kCatHands), false, 0, -1 },
    { "no case",              bit(R::kCatCase), false, 0, -1 },
    { "no shadow pass",       0, true, 0, -1 },
    { "no noise (marble)",    0, false, 1, -1 },
    { "one shadow tap",       0, false, 2, -1 },
    { "foveation 0 (none)",   0, false, 0, 0 },
    { "foveation 1",          0, false, 0, 1 },
    { "foveation 2",          0, false, 0, 2 },
    { "foveation 3 (Unreal)", 0, false, 0, 3 },
    { "nothing drawn",        0xFFFFFFFFu, true, 0, -1 },
    { "baseline again",       0, false, 0, -1 },
};
constexpr int kNumCfgs = static_cast<int>(sizeof(kCfgs) / sizeof(kCfgs[0]));
constexpr float kSettle = 1.0f, kMeasure = 3.0f;

} // namespace

void WarlokXrGame::start_perf_probe(const std::string& where) {
    probe_ = PerfProbe{};
    probe_.active = true;
    probe_.where = where;
    probe_.fov_before = xr_session_ ? xr_session_->foveation_level() : 0;
    WARLOK_LOG_INFO("PERFPROBE start on %s (%s), foveation %d: %d settings, %.0f s each", screen_name(), where.c_str(),
                    probe_.fov_before, kNumCfgs, kSettle + kMeasure);
}

void WarlokXrGame::tick_perf_probe(float dt) {
    if (!probe_.active) return;
    auto apply = [&](int i) {
        const ProbeCfg& c = kCfgs[i];
        renderer_->set_probe(c.hide, c.skip_shadow, c.shader);
        if (xr_session_) xr_session_->set_foveation_level(c.fov >= 0 ? c.fov : probe_.fov_before);
    };
    if (probe_.cfg < 0) { probe_.cfg = 0; probe_.t = 0.0f; apply(0); return; }
    probe_.t += dt;
    if (probe_.t > kSettle) {
        const auto& st = renderer_->last_frame_stats();
        probe_.gpu_sum += st.gpu_frame_ms;
        probe_.gpu_max = std::max(probe_.gpu_max, st.gpu_frame_ms);
        probe_.dt_sum += dt;
        ++probe_.n;
    }
    if (probe_.t < kSettle + kMeasure) return;
    const float gpu = probe_.n ? static_cast<float>(probe_.gpu_sum / probe_.n) : 0.0f;
    const float fps = probe_.dt_sum > 0.0 ? static_cast<float>(probe_.n / probe_.dt_sum) : 0.0f;
    WARLOK_LOG_INFO("PERFPROBE %-22s gpu %6.2f ms (max %6.2f), %5.1f fps, %u draws", kCfgs[probe_.cfg].name, gpu, probe_.gpu_max, fps,
                    renderer_->last_frame_stats().draw_calls);
    probe_.results.emplace_back(kCfgs[probe_.cfg].name, gpu);
    probe_.gpu_sum = probe_.dt_sum = 0.0;
    probe_.gpu_max = 0.0f;
    probe_.n = 0;
    probe_.t = 0.0f;
    if (++probe_.cfg < kNumCfgs) { apply(probe_.cfg); return; }
    // Done: the frame as it was, and what each part costs (baseline minus without it), dearest first.
    renderer_->set_probe(0, false, 0);
    if (xr_session_) xr_session_->set_foveation_level(probe_.fov_before);
    const float base = probe_.results.empty() ? 0.0f : 0.5f * (probe_.results.front().second + probe_.results.back().second);
    std::vector<std::pair<float, std::string>> costs;
    for (const auto& r : probe_.results) {
        if (r.first.rfind("baseline", 0) == 0) continue;
        costs.emplace_back(base - r.second, r.first);
    }
    std::sort(costs.begin(), costs.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    WARLOK_LOG_INFO("PERFPROBE done on %s (%s): baseline %.2f ms; what leaving each out saves:", screen_name(), probe_.where.c_str(), base);
    for (const auto& c : costs) WARLOK_LOG_INFO("PERFPROBE   %-22s %+6.2f ms", c.second.c_str(), c.first);
    probe_.active = false;
}

} // namespace warlok::game
