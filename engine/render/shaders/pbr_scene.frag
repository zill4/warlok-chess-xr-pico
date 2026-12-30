#version 450
#extension GL_EXT_multiview : enable
#include "common.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedoTex;
layout(set = 1, binding = 1) uniform sampler2D uOrmOrLightTex;  // R=AO, G=Rough, B=Metal (or UV1 lightmap for Hall)

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vWorldNormal;
layout(location = 2) in vec2 vUV0;
layout(location = 3) in vec2 vUV1;
layout(location = 4) in vec4 vColor;
layout(location = 5) in flat int vViewIdx;

layout(location = 0) out vec4 outColor;

// Compiled twice (render/CMakeLists.txt). As it is, for an opaque draw whose alpha can't fall under the cut (no texture of
// its own and an opaque tint; Renderer picks): nothing is discarded and no depth is written here, so the depth test runs
// before the shader (docs/XR_PORT_AUDIT.md E1). With WARLOK_DISCARD, for every other draw: the alpha cut-out as it was.
#ifndef WARLOK_DISCARD
layout(early_fragment_tests) in;
#endif

void main() {
    vec4 texBase = texture(uAlbedoTex, vUV0);
#ifdef WARLOK_DISCARD
    if (texBase.a * uPush.baseColor.a < 0.05) {
        discard;
    }
#endif

    int mode = int(uPush.pbrParams.w + 0.5);
    vec3 albedo = texBase.rgb * uPush.baseColor.rgb * vColor.rgb;

    if (mode == MAT_UNLIT_EMISS) {
        vec3 col = albedo + uPush.rimEmissive.rgb * uPush.rimEmissive.w;
        outColor = vec4(ACESFilm(col), texBase.a * uPush.baseColor.a);
        return;
    }

    if (mode == MAT_HALL_BAKED) {
        vec3 lm = texture(uOrmOrLightTex, vUV1).rgb;
        // Moody gothic candlelight hall grading: BaseTex(UV0) * Tint * LightTex(UV1)
        vec3 col = albedo * mix(vec3(0.28, 0.24, 0.22), lm * 1.15, 0.78);
        // Subtle Fresnel depth cue
        vec3 N = normalize(vWorldNormal);
        vec3 V = normalize(uScene.eyePos[vViewIdx].xyz - vWorldPos);
        float fres = pow(1.0 - max(dot(N, V), 0.0), 4.0);
        col += uScene.skySH0.rgb * fres * uPush.rimEmissive.w * 0.22;
        outColor = vec4(ACESFilm(col), 1.0);
        return;
    }

    vec3 orm = texture(uOrmOrLightTex, vUV0).rgb;
    float ao = mix(1.0, orm.r, 0.75);
    float rawRough = clamp(orm.g * uPush.pbrParams.x + uPush.pbrParams.y, 0.05, 1.0);
    float rawMetal = clamp(orm.b * uPush.pbrParams.z, 0.0, 1.0);

    float rough = rawRough;
    float metal = rawMetal;

    // HARD RULE (AGENTS.md): Monsters are never shiny!
    if (mode == MAT_FIGURE) {
        float rMin = uScene.params.y;   // warlok.FigureRoughMin (0.60)
        float mScale = uScene.params.z; // warlok.FigureMetalScale (0.25)
        rough = clamp(rMin + rawRough * (1.0 - rMin), rMin, 1.0);
        metal = rawMetal * mScale;
    }

    vec3 N = normalize(vWorldNormal);
    if (!gl_FrontFacing) N = -N;
    vec3 V = normalize(uScene.eyePos[vViewIdx].xyz - vWorldPos);
    float NdotV = max(dot(N, V), 0.001);

    vec3 F0 = mix(vec3(0.04), albedo, metal);

    // 1. Directional key sun + 1-cascade PCF piece shadow
    vec3 Lsun = normalize(uScene.sunDirIntensity.xyz);
    float shadow = EvalShadowPCF(vWorldPos, N);
    vec3 Lo = EvalLightGGX(N, V, Lsun, uScene.sunColor.rgb * uScene.sunDirIntensity.w, albedo, rough, metal, F0) * shadow;

    // 2. Inverse-square overhead table chandelier spotlight
    vec3 toSpot = uScene.spotPosRadius.xyz - vWorldPos;
    float distSq = max(dot(toSpot, toSpot), 0.04);
    vec3 Lspot = toSpot * inversesqrt(distSq);
    float atten = 1.0 / (1.0 + distSq * uScene.spotPosRadius.w);
    float cosAng = dot(-Lspot, normalize(uScene.spotDirCos.xyz));
    float spotCone = smoothstep(uScene.spotDirCos.w - 0.25, uScene.spotDirCos.w + 0.12, cosAng);
    vec3 spotRad = uScene.spotColor.rgb * uScene.spotColor.a * atten * spotCone;
    Lo += EvalLightGGX(N, V, Lspot, spotRad, albedo, rough, metal, F0);

    // 3. L1 Sky SH diffuse + EnvBRDFApprox specular fill
    vec3 ambDiff = EvalSkySH(N) * albedo * (1.0 - metal) * ao;
    vec3 R = reflect(-V, N);
    vec3 envSpecColor = EvalSkySH(R) * uScene.skySH0.w;
    vec3 ambSpec = EnvBRDFApprox(F0, rough, NdotV) * envSpecColor * ao;

    // 4. Rim highlight (subtle statue silhouette + selection/hover glow)
    float rim = pow(clamp(1.0 - NdotV, 0.0, 1.0), 4.5);
    vec3 rimGlow = uPush.rimEmissive.rgb * (rim * uPush.rimEmissive.w);

    vec3 color = Lo + (ambDiff + ambSpec) * uScene.sunColor.a + rimGlow;
    outColor = vec4(ACESFilm(color), texBase.a * uPush.baseColor.a);
}
