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
layout(location = 2) out vec2 vUV0;
layout(location = 3) out vec2 vUV1;
layout(location = 4) out vec4 vColor;
layout(location = 5) out flat int vViewIdx;

void main() {
    vec4 localPos = vec4(inPos, 1.0);
    vec3 localNorm = inNormal;

    int skinBase = int(uPush.extra.x);
    if (skinBase >= 0) {
        float wSum = inWeights.x + inWeights.y + inWeights.z + inWeights.w;
        if (wSum > 0.0001) {
            vec4 w = inWeights / wSum;
            mat4 skinMat =
                uSkin.joints[skinBase + int(inJoints.x)] * w.x +
                uSkin.joints[skinBase + int(inJoints.y)] * w.y +
                uSkin.joints[skinBase + int(inJoints.z)] * w.z +
                uSkin.joints[skinBase + int(inJoints.w)] * w.w;
            localPos = skinMat * localPos;
            localNorm = mat3(skinMat) * localNorm;
        }
    }

    vec4 worldPos = uPush.model * localPos;
    mat3 normMat = transpose(inverse(mat3(uPush.model)));
    vWorldPos = worldPos.xyz;
    vWorldNormal = normalize(normMat * localNorm);
    float uvScale = (uPush.extra.y > 0.001) ? uPush.extra.y : 1.0;
    vUV0 = inUV0 * uvScale;
    vUV1 = inUV1;
    vColor = inColor;
    vViewIdx = gl_ViewIndex;
    gl_Position = uScene.viewProj[gl_ViewIndex] * worldPos;
}
