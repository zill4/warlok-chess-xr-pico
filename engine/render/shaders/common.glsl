// Shared UBO, lighting, and PBR math for Warlok Chess XR Vulkan 1.3 renderer.
#ifndef WARLOK_COMMON_GLSL
#define WARLOK_COMMON_GLSL

layout(set = 0, binding = 0) uniform SceneUBO {
    mat4 viewProj[2];
    vec4 eyePos[2];
    mat4 shadowViewProj;
    vec4 sunDirIntensity;   // xyz = normalized toward sun, w = intensity
    vec4 sunColor;          // rgb = linear color, a = ambient scale
    vec4 spotPosRadius;     // xyz = overhead table lamp pos (m), w = invSqRadius
    vec4 spotDirCos;        // xyz = spot aim dir (downward), w = inner/outer cone param
    vec4 spotColor;         // rgb = warm table spotlight color, a = intensity
    vec4 skySH0;            // L0 ambient RGB, w = env reflect intensity
    vec4 skySH1;            // L1 Y-gradient RGB (up vs down)
    vec4 skySH2;            // L1 Z/X warm/cool tint RGB
    vec4 params;            // x = time, y = figureRoughMin (0.6), z = figureMetalScale (0.25), w = shadowStrength
    // Library materials (lib_scene.frag), 2026-12-04
    vec4 sh9[9];            // sky light irradiance SH (rgb)
    vec4 envParams;         // x = env mips, y = sky intensity, z = has env
    vec4 lampPos;           // xyz, w = radius (m)
    vec4 lampDir;           // xyz (from the lamp), w = cos outer
    vec4 lampColor;         // rgb = linear colour x intensity at 1 m, w = cos inner
    vec4 fake[4];           // family runtime inputs
    mat4 ueFromWorld;       // engine world (m) -> Unreal world (uu), for Unreal's world-space materials (board tops, marble)
    vec4 probe;             // the perf probe's switches (diagnostics only): x = no noise, y = one shadow tap
} uScene;

layout(set = 0, binding = 1) readonly buffer SkinBuffer {
    mat4 joints[];
} uSkin;

layout(set = 0, binding = 2) uniform sampler2DShadow uShadowMap;
layout(set = 0, binding = 3) uniform sampler2D uEnvMap;   // lat-long HDR (Unreal's sky cubemap), mips by roughness

layout(push_constant) uniform PushData {
    mat4 model;
    vec4 baseColor;         // rgba tint
    vec4 pbrParams;         // x = roughScale, y = roughAdd, z = metallic, w = flags/mode
    vec4 rimEmissive;       // rgb = rim or emissive color, w = strength
    vec4 extra;             // x = skinBase (<0 static), y = uvScale, z = aux0, w = aux1
} uPush;

const float PI = 3.14159265359;

// Mode constants packed in int(uPush.pbrParams.w + 0.5)
const int MAT_FIGURE       = 0;  // Rigged monster / statue: strict matte clamp (never shiny)
const int MAT_PROP_PBR     = 1;  // Table, briefcase, chips, tiles, brass, leather
const int MAT_HALL_BAKED   = 2;  // Unlit baked lightmap Hall3D (UV0 base * UV1 lightmap * 2.0)
const int MAT_UNLIT_EMISS  = 3;  // Glowing buttons, stamps, rings, spell pillars

float DistributionGGX(float NdotH, float rough) {
    float a = rough * rough;
    float a2 = a * a;
    float d = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-5);
}

float GeometrySchlickGGX(float NdotV, float rough) {
    float r = rough + 1.0;
    float k = (r * r) * 0.125;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float GeometrySmith(float NdotV, float NdotL, float rough) {
    return GeometrySchlickGGX(NdotV, rough) * GeometrySchlickGGX(NdotL, rough);
}

vec3 FresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// UE Mobile EnvBRDFApprox (Karis 2014)
vec3 EnvBRDFApprox(vec3 SpecularColor, float Roughness, float NoV) {
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = Roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
    vec2 AB = vec2(-1.04, 1.04) * a004 + r.zw;
    return SpecularColor * AB.x + AB.y;
}

vec3 EvalLightGGX(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float rough, float metal, vec3 F0) {
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0) return vec3(0.0);
    float NdotV = max(dot(N, V), 0.001);
    vec3 H = normalize(V + L);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    float D = DistributionGGX(NdotH, rough);
    float G = GeometrySmith(NdotV, NdotL, rough);
    vec3  F = FresnelSchlick(HdotV, F0);

    vec3 spec = (D * G * F) / max(4.0 * NdotV * NdotL, 0.001);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metal);
    return (kD * albedo / PI + spec) * radiance * NdotL;
}

vec3 EvalSkySH(vec3 N) {
    // L0 + L1 hemisphere ambient tuned to match Hall3D warm chandeliers & cool stone vaults
    vec3 sh = uScene.skySH0.rgb + uScene.skySH1.rgb * N.y + uScene.skySH2.rgb * (N.z * 0.6 + N.x * 0.4);
    return max(sh, vec3(0.02));
}

float EvalShadowPCF(vec3 worldPos, vec3 N) {
    vec4 ls = uScene.shadowViewProj * vec4(worldPos + N * 0.004, 1.0);
    vec3 proj = ls.xyz / max(ls.w, 1e-5);
    vec2 uv = proj.xy * 0.5 + 0.5;
    if (uv.x < 0.01 || uv.x > 0.99 || uv.y < 0.01 || uv.y > 0.99 || proj.z < 0.0 || proj.z > 1.0) {
        return 1.0;
    }
    float bias = 0.0015;
    if (uScene.probe.y > 0.5) return texture(uShadowMap, vec3(uv, proj.z - bias));   // the perf probe: one tap
    // The 3 x 3 filter of bilinear comparisons, in four taps (docs/XR_PORT_AUDIT.md E13). Nine bilinear taps a texel apart
    // weigh the 4 x 4 texels under them (1 - f, 1, 1, f) / 3 along each axis, f the sample's fraction between texel centres.
    // Two bilinear taps an axis give the same weights: one between the first pair, placed so the pair weighs (1 - f) : 1, and
    // one between the second pair, placed so it weighs 1 : f. The same footprint and weights, to the filter's own rounding.
    vec2 st = uv * 1024.0 - 0.5;
    vec2 i = floor(st);
    vec2 f = st - i;
    vec2 w0 = 2.0 - f;
    vec2 w1 = 1.0 + f;
    vec2 p0 = (i - 0.5 + 1.0 / w0) * (1.0 / 1024.0);   // texel i - 1 plus 1 / (2 - f) of the way to texel i
    vec2 p1 = (i + 1.5 + f / w1) * (1.0 / 1024.0);     // texel i + 1 plus f / (1 + f) of the way to texel i + 2
    float z = proj.z - bias;
    float sum = w0.x * w0.y * texture(uShadowMap, vec3(p0.x, p0.y, z)) + w1.x * w0.y * texture(uShadowMap, vec3(p1.x, p0.y, z))
              + w0.x * w1.y * texture(uShadowMap, vec3(p0.x, p1.y, z)) + w1.x * w1.y * texture(uShadowMap, vec3(p1.x, p1.y, z));
    float vis = sum / 9.0;
    return mix(1.0, vis, uScene.params.w);
}

// ACES filmic tone curve (matched to crisp non-muddy XR tabletop look)
vec3 ACESFilm(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

#endif
