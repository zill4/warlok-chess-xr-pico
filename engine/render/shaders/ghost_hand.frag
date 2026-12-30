#version 450
#extension GL_EXT_multiview : enable
#include "common.glsl"

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vWorldNormal;
layout(location = 2) in flat int vViewIdx;

layout(location = 0) out vec4 outColor;

// Matches M_XRGhostHand:
//   Color * (Core(0.10) + Rim(0.90) * pow(1 - NdotV, 2.5)) * WristFade * Opacity
// Push mapping:
//   uPush.baseColor   = (r, g, b, opacity)
//   uPush.pbrParams   = (wristPos.x, wristPos.y, wristPos.z, fadeLenMeters)
//   uPush.rimEmissive = (handDir.x, handDir.y, handDir.z, pinchGlow)
void main() {
    vec3 N = normalize(vWorldNormal);
    vec3 V = normalize(uScene.eyePos[vViewIdx].xyz - vWorldPos);
    float fres = pow(clamp(1.0 - abs(dot(N, V)), 0.0, 1.0), 2.5);
    float coreRim = 0.12 + 0.88 * fres;

    vec3 wristPos = uPush.pbrParams.xyz;
    float fadeLen = max(uPush.pbrParams.w, 0.01);
    vec3 handDir = normalize(uPush.rimEmissive.xyz + vec3(0.0, 0.0, 1e-5));
    float wristFade = clamp(dot(vWorldPos - wristPos, handDir) / fadeLen, 0.0, 1.0);

    float alpha = coreRim * wristFade * uPush.baseColor.a;
    vec3 col = uPush.baseColor.rgb * (1.0 + uPush.rimEmissive.w * 0.65) * alpha;
    outColor = vec4(col, alpha);
}
