#version 450
#extension GL_EXT_multiview : enable
#include "common.glsl"

layout(set = 1, binding = 0) uniform sampler2D uMainTex;
layout(set = 1, binding = 1) uniform sampler2D uAuxTex;

layout(location = 0) in vec2 vUV0;
layout(location = 1) in vec4 vColor;
layout(location = 2) in vec3 vWorldPos;

layout(location = 0) out vec4 outColor;

// Mode in int(uPush.pbrParams.w + 0.5):
//   0 = Crisp UI / Card quad (premultiplied/straight alpha, optional rounded bevel)
//   1 = Analytic Board Highlight / Owner / Ready Frame (pure ALU, zero textures)
//   2 = M_PR_DuelSmoke dual-panning atmospheric smoke backdrop
//   3 = M_XRDuelFloor radial-fade marble floor
//   4 = Animated Terrain overlay (water / lava / void / shadow)
void main() {
    int mode = int(uPush.pbrParams.w + 0.5);

    if (mode == 0) {
        // extra.x: shown down to this far from the top (a page typing in); 0 shows it all.
        if (uPush.extra.x > 0.0 && vUV0.y > uPush.extra.x) discard;
        // extra.yz + pbrParams.yz: the part of the texture shown (u, v, width, height; the renderer sets 0, 0, 1, 1 unless asked).
        vec4 t = texture(uMainTex, uPush.extra.yz + vUV0 * uPush.pbrParams.yz);
        // pbrParams.x < 0: the texture is premultiplied (a page's clear layer, painted onto nothing: the lid's layered
        // glass). Its colour goes back to straight here, so the blend's multiply by alpha gives the premultiplied "over".
        if (uPush.pbrParams.x < 0.0) t.rgb /= max(t.a, 1.0 / 255.0);
        vec4 c = t * uPush.baseColor * vColor;
        // Subtle warm paper/card highlight boost if rimEmissive.w > 0
        c.rgb += uPush.rimEmissive.rgb * uPush.rimEmissive.w * t.a;
        if (c.a < 0.01) discard;
        outColor = c;
        return;
    }

    if (mode == 1) {
        // Crisp ALU frame on tile: uPush.pbrParams.x = border thickness (0.04..0.14), y = fill alpha, z = pulse speed
        vec2 d = min(vUV0, 1.0 - vUV0);
        float edgeDist = min(d.x, d.y);
        float border = uPush.pbrParams.x;
        float frameMask = 1.0 - smoothstep(border * 0.72, border, edgeDist);
        float pulse = 0.85 + 0.15 * sin(uScene.params.x * max(uPush.pbrParams.z, 2.5));
        float alpha = max(frameMask * 0.92, uPush.pbrParams.y) * uPush.baseColor.a * pulse;
        if (alpha < 0.01) discard;
        outColor = vec4(uPush.baseColor.rgb * (0.9 + 0.35 * frameMask), alpha);
        return;
    }

    if (mode == 2) {
        // M_PR_DuelSmoke: dual panning smoke over backdrop
        float t = uScene.params.x;
        vec2 uv1 = vUV0 * vec2(1.4, 1.1) + vec2(t * 0.018, -t * 0.009);
        vec2 uv2 = vUV0 * vec2(2.3, 1.8) + vec2(-t * 0.012, t * 0.014);
        float s1 = texture(uAuxTex, uv1).r;
        float s2 = texture(uAuxTex, uv2).r;
        float smoke = clamp((s1 * 0.6 + s2 * 0.4) * 1.25, 0.0, 1.0);
        vec3 bg = texture(uMainTex, vUV0).rgb;
        vec3 col = mix(bg * 0.45, uPush.baseColor.rgb, smoke * 0.55);
        outColor = vec4(ACESFilm(col), uPush.baseColor.a);
        return;
    }

    if (mode == 3) {
        // M_XRDuelFloor: radial fade around center
        float dist = length(vUV0 - vec2(0.5)) * 2.0;
        float fade = 1.0 - smoothstep(0.55, 1.0, dist);
        vec3 tex = texture(uMainTex, vUV0 * 4.0).rgb * uPush.baseColor.rgb;
        outColor = vec4(ACESFilm(tex), fade * uPush.baseColor.a);
        return;
    }

    // Mode 4: Animated terrain shader (water / lava / void)
    float t = uScene.params.x;
    float wave = sin(vUV0.x * 16.0 + t * 2.4) * cos(vUV0.y * 14.0 - t * 1.9);
    vec3 col = uPush.baseColor.rgb * (0.85 + 0.25 * wave) + uPush.rimEmissive.rgb * max(0.0, wave) * uPush.rimEmissive.w;
    outColor = vec4(ACESFilm(col), uPush.baseColor.a);
}
