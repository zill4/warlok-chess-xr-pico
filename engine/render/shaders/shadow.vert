#version 450
#include "common.glsl"

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUV0;
layout(location = 3) in vec2 inUV1;
layout(location = 4) in vec4 inColor;
layout(location = 5) in uvec4 inJoints;
layout(location = 6) in vec4 inWeights;

void main() {
    vec4 localPos = vec4(inPos, 1.0);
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
        }
    }
    gl_Position = uScene.shadowViewProj * (uPush.model * localPos);
}
