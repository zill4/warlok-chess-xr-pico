#pragma once

// Unreal's space, for parts the engine composes the way Unreal's code does (the briefcase, the duel table): transforms
// in Unreal units (uu, Z up, left-handed), meshes in Unreal cm, converted once to engine metres. The same mapping as
// engine/tools/cook_materials.py uses for the level (2026-12-04).

#include "render/material_library.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>

namespace warlok::game::ue {

constexpr float kWorldToMeters = 2030.0f;   // uu a metre at warlok.XR.BoardWidthCm 40 (cook_materials.py)
constexpr float kFloorZUu = -1530.3f;       // the tracking floor under the seat, uu
constexpr float kBoardTopY = 0.76f;         // TableHeightMeters: the board top over the floor (m)

inline float smoothstep(float a, float b, float t) {
    if (b <= a) return t >= b ? 1.0f : 0.0f;
    const float x = std::clamp((t - a) / (b - a), 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

inline glm::mat4 from_rows(const float r[4][4]) {
    glm::mat4 m(1.0f);
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col) m[col][row] = r[row][col];
    return m;
}

// Unreal uu -> engine metres: R (x, y, z) = (-x, z, -y), less the floor, over WorldToMeters.
inline const glm::mat4& to_engine() {
    static const glm::mat4 m = [] {
        const float k = 1.0f / kWorldToMeters;
        const float r[4][4] = { { -k, 0, 0, 0 }, { 0, 0, k, -kFloorZUu * k }, { 0, -k, 0, 0 }, { 0, 0, 0, 1 } };
        return from_rows(r);
    }();
    return m;
}

// glTF mesh metres -> Unreal mesh cm: (x, z, y) * 100.
inline const glm::mat4& gltf_to_ue() {
    static const glm::mat4 m = [] {
        const float r[4][4] = { { 100, 0, 0, 0 }, { 0, 0, 100, 0 }, { 0, 100, 0, 0 }, { 0, 0, 0, 1 } };
        return from_rows(r);
    }();
    return m;
}

// FQuat(Axis, Angle) as a matrix (same maths on Unreal's axes).
inline glm::mat4 rot(const glm::vec3& axis, float deg) {
    return glm::mat4_cast(glm::angleAxis(glm::radians(deg), axis));
}

// FRotator(Pitch, Yaw, Roll) as Unreal composes it: roll about X, then pitch about Y, then yaw about Z.
inline glm::mat4 rotator(float pitch, float yaw, float roll) {
    return rot({ 0, 0, 1 }, yaw) * rot({ 0, 1, 0 }, -pitch) * rot({ 1, 0, 0 }, -roll);
}

inline glm::mat4 trs(const glm::vec3& t, const glm::mat4& r = glm::mat4(1.0f), const glm::vec3& s = glm::vec3(1.0f)) {
    return glm::translate(glm::mat4(1.0f), t) * r * glm::scale(glm::mat4(1.0f), s);
}

inline glm::mat4 socket(const render::UeSocket* s) {
    if (!s) return glm::mat4(1.0f);
    const glm::quat q(s->quat.w, s->quat.x, s->quat.y, s->quat.z);
    return glm::translate(glm::mat4(1.0f), s->loc) * glm::mat4_cast(q) * glm::scale(glm::mat4(1.0f), s->scale);
}

// A mesh's model matrix in engine space for an Unreal world transform (uu, acting on the mesh's cm), after `place`
// (the engine's table placement, applied in engine space).
inline glm::mat4 model(const glm::mat4& place, const glm::mat4& ue_world) {
    return place * to_engine() * ue_world * gltf_to_ue();
}

} // namespace warlok::game::ue
