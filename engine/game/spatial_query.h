#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace warlok::game {

struct Ray {
    glm::vec3 origin{0.0f};
    glm::vec3 dir{0.0f, 0.0f, -1.0f};
};

struct WorldQuad {
    glm::vec3 center{0.0f};
    glm::vec3 right{1.0f, 0.0f, 0.0f};
    glm::vec3 up{0.0f, 1.0f, 0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    float width = 0.4f;
    float height = 0.25f;

    glm::mat4 model_matrix() const {
        glm::mat4 m(1.0f);
        m[0] = glm::vec4(right * width, 0.0f);
        m[1] = glm::vec4(up * height, 0.0f);
        m[2] = glm::vec4(normal, 0.0f);
        m[3] = glm::vec4(center, 1.0f);
        return m;
    }
};

inline bool ray_intersect_quad(const Ray& r, const WorldQuad& q, float max_dist,
                               float& out_t, float& out_u, float& out_v) {
    const float denom = glm::dot(r.dir, q.normal);
    if (std::fabs(denom) < 1e-5f) return false;
    const float t = glm::dot(q.center - r.origin, q.normal) / denom;
    if (t < 0.01f || t > max_dist) return false;
    const glm::vec3 hit = r.origin + r.dir * t;
    const glm::vec3 rel = hit - q.center;
    const float u = glm::dot(rel, q.right) / q.width + 0.5f;
    const float v = 0.5f - glm::dot(rel, q.up) / q.height; // UV top-down matching UiCanvas!
    if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) return false;
    out_t = t;
    out_u = u;
    out_v = v;
    return true;
}

inline bool ray_intersect_plane_y(const Ray& r, float plane_y, float max_dist, glm::vec3& out_hit) {
    if (std::fabs(r.dir.y) < 1e-5f) return false;
    const float t = (plane_y - r.origin.y) / r.dir.y;
    if (t < 0.01f || t > max_dist) return false;
    out_hit = r.origin + r.dir * t;
    return true;
}

inline bool ray_intersect_sphere(const Ray& r, const glm::vec3& center, float radius, float& out_t) {
    const glm::vec3 oc = r.origin - center;
    const float b = glm::dot(oc, r.dir);
    const float c = glm::dot(oc, oc) - radius * radius;
    const float disc = b * b - c;
    if (disc < 0.0f) return false;
    const float s = std::sqrt(disc);
    float t = -b - s;
    if (t < 0.01f) t = -b + s;
    if (t < 0.01f) return false;
    out_t = t;
    return true;
}

// A fingertip press on a page, as Unreal's hands-native poke does it (WarlokXRPlayerController.cpp:2100-2186). One state
// a hand, over every pressable face at once:
//  - the tip is lightly filtered (One Euro, 3 Hz + 0.4 Hz per cm/s), so a centimetre of tracking jitter can't press or
//    release by itself;
//  - the face under the tip is the nearest it is over, from 4 cm behind to 5 cm in front; while pressed, only the face it
//    pressed, and the press stays where it began (a finger drifting sideways doesn't slide off the button);
//  - a press needs an approach from the front: the tip must have been over 1.5 cm in front, and is now within 0.3 cm,
//    and the page has been up a moment (quiet). A finger coming in from the side or from behind arms nothing;
//  - it lets go once the tip backs off past 2.2 cm, and that is the click (Unreal's buttons click on release).
struct PokeFace {
    int slot = -1;
    WorldQuad quad;
};

struct PokeHand {
    enum class Event { None, Press, Click };
    struct Result {
        Event ev = Event::None;
        bool over = false;      // the tip is over a face: (slot, u, v) is what it points at (the press point while down)
        int slot = -1;
        float u = 0.0f, v = 0.0f;
        float depth = 0.0f;     // metres in front of the face (negative: through it)
    };

    bool have = false;
    glm::vec3 f{0.0f}, df{0.0f};   // the filtered tip and its speed (m/s)
    bool armed = false, down = false;
    bool over = false;             // the tip was over a face at the last update (the fingertip bead's "at a page")
    int slot = -1;
    float press_u = 0.0f, press_v = 0.0f;

    void lose() { have = false; armed = false; down = false; over = false; slot = -1; }

    Result update(const glm::vec3& raw_tip, const PokeFace* faces, int n, float dt, bool quiet) {
        dt = std::max(1e-4f, dt);
        if (!have || glm::length(f - raw_tip) > 0.20f) {
            f = raw_tip; df = glm::vec3(0.0f); have = true;
        } else {
            auto alpha = [dt](float hz) { const float tau = 1.0f / (2.0f * 3.14159265f * hz); return 1.0f / (1.0f + tau / dt); };
            df = glm::mix(df, (raw_tip - f) / dt, alpha(1.0f));
            f = glm::mix(f, raw_tip, alpha(3.0f + 0.4f * glm::length(df) * 100.0f));
        }
        Result r;
        float best = 99.0f;
        for (int i = 0; i < n; ++i) {
            if (down && faces[i].slot != slot) continue;
            const WorldQuad& q = faces[i].quad;
            const glm::vec3 rel = f - q.center;
            const float d = glm::dot(rel, q.normal);
            const float u = glm::dot(rel, q.right) / q.width + 0.5f;
            const float v = 0.5f - glm::dot(rel, q.up) / q.height;
            if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f || d >= 0.12f || d <= -0.08f || std::abs(d) >= std::abs(best)) continue;
            best = d;
            r.over = true; r.slot = faces[i].slot; r.u = u; r.v = v; r.depth = d;
        }
        over = r.over;
        if (!r.over) {
            // If the finger was pressed and pulled cleanly back past the 12 cm hover envelope in one fast frame,
            // fire the Click instead of silently swallowing the tap (Playtest 29).
            if (down) {
                for (int i = 0; i < n; ++i) {
                    if (faces[i].slot != slot) continue;
                    const WorldQuad& q = faces[i].quad;
                    const glm::vec3 rel = f - q.center;
                    const float d = glm::dot(rel, q.normal);
                    const float u = glm::dot(rel, q.right) / q.width + 0.5f;
                    const float v = 0.5f - glm::dot(rel, q.up) / q.height;
                    if (d > 0.022f && u >= -0.15f && u <= 1.15f && v >= -0.15f && v <= 1.15f) {
                        r.over = true; r.slot = slot; r.u = press_u; r.v = press_v; r.depth = d;
                        r.ev = Event::Click;
                    }
                    break;
                }
            }
            down = false; armed = false; slot = -1;
            return r;
        }
        if (!down) {
            if (r.depth > 0.015f) armed = true;
            if (armed && r.depth <= 0.004f && !quiet) {
                down = true; armed = false;
                slot = r.slot; press_u = r.u; press_v = r.v;
                r.ev = Event::Press;
            }
        } else {
            r.u = press_u; r.v = press_v;
            if (r.depth > 0.022f) {
                down = false;
                r.ev = Event::Click;
            }
        }
        return r;
    }
};

} // namespace warlok::game
