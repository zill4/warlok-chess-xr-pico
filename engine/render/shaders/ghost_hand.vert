#version 450
#extension GL_EXT_multiview : enable
#include "common.glsl"

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUV0;
layout(location = 3) in vec2 inUV1;
layout(location = 4) in vec4 inColor;
layout(location = 5) in uvec4 inJoints;
layout(location = 6) in vec4 inWeights;

layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec3 vWorldNormal;
layout(location = 2) out flat int vViewIdx;

void main() {
    vec4 wp = uPush.model * vec4(inPos, 1.0);
    vWorldPos = wp.xyz;
    vWorldNormal = normalize(mat3(uPush.model) * inNormal);
    vViewIdx = gl_ViewIndex;
    gl_Position = uScene.viewProj[gl_ViewIndex] * wp;
}
