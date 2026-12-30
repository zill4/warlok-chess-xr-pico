#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace warlok::motion {

// First-class motion system implementing AGENTS.md's silky-smooth animation rule:
// - Fast start and soft landing ("like a card slid across felt"): never linear, no bounce on everyday moves.
// - Slides: 180-320 ms; select/lift: 120-160 ms; fades: 120-220 ms.
// - Interruptible from current value without restarting or stuttering; never blocks input; respects reduced motion.

enum class Ease : uint8_t {
    OutCubic,    // 1 - (1 - t)^3  (default everyday slide/lift)
    OutQuart,    // 1 - (1 - t)^4  (extra-crisp snap landing)
    InOutCubic,  // smooth symmetric transition (briefcase lid, duel dome)
};

constexpr float kSelectSec  = 0.14f; // 120-160 ms: selecting/lifting a card or highlight
constexpr float kFlipSec    = 0.18f; // card turn-over
constexpr float kSlideSec   = 0.24f; // 180-320 ms: card/piece travel across table
constexpr float kFadeOutSec = 0.12f; // crisp fade out
constexpr float kFadeInSec  = 0.22f; // soft fade in

inline float evaluate(Ease curve, float t) {
    const float u = std::clamp(t, 0.0f, 1.0f);
    const float inv = 1.0f - u;
    switch (curve) {
        case Ease::OutCubic:   return 1.0f - inv * inv * inv;
        case Ease::OutQuart:   return 1.0f - inv * inv * inv * inv;
        case Ease::InOutCubic: return (u < 0.5f) ? (4.0f * u * u * u) : (1.0f - 4.0f * inv * inv * inv);
    }
    return 1.0f - inv * inv * inv;
}

template <typename T>
inline bool nearly_equal(const T& a, const T& b, float eps = 1e-4f) {
    if constexpr (std::is_floating_point_v<T>) {
        return std::fabs(a - b) <= eps;
    } else {
        return a == b;
    }
}

template <typename T>
struct Tween {
    T from{};
    T to{};
    T value{};
    float elapsed = 0.0f;
    float duration = 0.0f;
    Ease curve = Ease::OutCubic;
    bool active = false;

    explicit Tween(const T& initial = T{}) : from(initial), to(initial), value(initial) {}

    void snap(const T& v) {
        from = to = value = v;
        elapsed = duration = 0.0f;
        active = false;
    }

    // Re-aims smoothly from the LIVE current value. Re-requesting the same target never restarts or stutters.
    void retarget(const T& target, float dur_sec, bool reduced_motion, Ease e = Ease::OutCubic) {
        if (nearly_equal(target, to)) {
            if (reduced_motion && active) snap(target);
            return;
        }
        if (reduced_motion || dur_sec <= 1e-5f) {
            snap(target);
            return;
        }
        from = value;
        to = target;
        elapsed = 0.0f;
        duration = dur_sec;
        curve = e;
        active = true;
    }

    bool tick(float dt) {
        if (!active) return false;
        elapsed += std::max(dt, 0.0f);
        if (elapsed >= duration) {
            value = to;
            active = false;
            return false;
        }
        const float alpha = evaluate(curve, elapsed / duration);
        value = from + (to - from) * alpha;
        return true;
    }
};

// Frame-rate-independent exponential approach (reaches 99% of target in settle_sec at any Hz: 60/72/90/120).
template <typename T>
inline T exp_approach(const T& current, const T& target, float dt, float settle_sec, bool reduced_motion) {
    if (reduced_motion || settle_sec <= 1e-5f) return target;
    const float alpha = 1.0f - std::exp(-4.6051702f * std::max(dt, 0.0f) / settle_sec);
    return current + (target - current) * alpha;
}

} // namespace warlok::motion
