#version 450
#extension GL_EXT_multiview : enable
#include "common.glsl"

// Unreal's materials as the headset draws them (2026-12-04). One path per base material ("family", see
// render/material_library.h), each a transcription of the Unreal graph; parameters come from each material instance
// (engine/tools/cook_materials.py). Section numbers refer to the port spec written from the Tools/setup_*.py builders
// (docs/UNREAL_MATERIALS_SPEC.md).
//
// The headset runs Unreal's mobile forward renderer with r.MobileHDR=False: lighting in linear, no tonemapper, no
// post, written linear into an sRGB target and clamped by it. So nothing here tonemaps.
// On the headset the Android profile's warlok.XR.SetLit 0 swaps the table set's M_XRSet for M_XRSetFakeLit and the
// props' / case's M_Tile3D for M_XRTileFakeLit (WarlokXRPlayerController.cpp ApplySetLit); those two are what we draw.
//
// Compiled twice (render/CMakeLists.txt). As it is, for every opaque and blended material: no fragment is discarded and
// no depth is written here, so the depth test runs before the shader and the tile GPU can reject a hidden pixel unshaded
// (docs/XR_PORT_AUDIT.md E1). With WARLOK_DISCARD, for the masked materials (M_XRHallBakedMasked), which cut pixels out.
#ifndef WARLOK_DISCARD
layout(early_fragment_tests) in;
#endif

layout(set = 1, binding = 0) uniform MatParams {
    vec4 tint;      // Tint / Color
    vec4 color1;    // EmissiveColor / ReflTint / SpecColor / GlowColor / RimColor
    vec4 s0;        // RoughScale|Roughness, RoughAdd, MetalScale|Metallic, Specular
    vec4 s1;        // LMScale, ReflStrength|Strength|Glow|Brightness|Intensity, BaseReflectFraction, EmissiveStrength
    vec4 s2;        // UVScale|TexScale, EmissivePulse, EmissivePulseSpeed, RimStrength (mask clip for masked)
    ivec4 info;     // family, blend, texture bits (1 base, 2 normal, 4 rough/metal, 8 light, 16 aux), flags
    vec4 x[24];     // M_TileMarble's Ivory/Black Base, Vein, Fine; the FX families' scalars x[0..11], colours x[12..23]
} uMat;

// The FX families' parameters, in the order Renderer::get_library_set packs them (fx_params in renderer.cpp).
float SP(int i) { return uMat.x[i >> 2][i & 3]; }
vec3 VP(int i) { return uMat.x[12 + i].rgb; }

layout(set = 1, binding = 1) uniform sampler2D tBase;
layout(set = 1, binding = 2) uniform sampler2D tNormal;
layout(set = 1, binding = 3) uniform sampler2D tRM;
layout(set = 1, binding = 4) uniform sampler2D tLight;
layout(set = 1, binding = 5) uniform sampler2D tAux;

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vWorldNormal;
layout(location = 2) in vec2 vUV0;
layout(location = 3) in vec2 vUV1;
layout(location = 4) in vec4 vColor;
layout(location = 5) in flat int vViewIdx;
layout(location = 6) in vec4 vWorldTangent;
layout(location = 7) in flat vec3 vObjPos;

layout(location = 0) out vec4 outColor;

// render::MatFamily
const int F_DEFAULT = 0, F_TILE3D = 1, F_XRSET = 2, F_HALLBAKED = 3, F_HALLBAKEDREFL = 4, F_HALLVC = 5,
          F_HALLGLASS = 6, F_HALLGLOW = 7, F_FIGURE = 8, F_GLOW = 9, F_ADDGLOW = 10, F_REALMLIT = 11,
          F_TRANSLUCENT = 12, F_FX = 13, F_DUELSMOKE = 14, F_DUELFLOOR = 15, F_TILEMARBLE = 16, F_TILETOPWORLD = 17,
          F_FXWATER = 18, F_FXLAVA = 19, F_FXDISK = 20, F_FXVOID = 21, F_FXGLOWPULSE = 22, F_FXHIGHLIGHT = 23,
          F_FXSTARGROUND = 24, F_TILE3DEMISSIVE = 25;
const vec3 LUM = vec3(0.3, 0.59, 0.11);
const int B_OPAQUE = 0, B_MASKED = 1, B_TRANSLUCENT = 2, B_ADDITIVE = 3;

// Runtime light inputs (UpdateFakeLight, spec section 15), packed by WarlokXrGame::apply_level_lighting.
#define SUN_DIR    uScene.fake[0].xyz   // engine axes, towards the sun
#define SUN_ON     uScene.fake[0].w     // 1 when a directional light exists (the duel board's), else 0
#define SUN_LIGHT  uScene.fake[1].rgb   // TileFakeLit / lit SunLight (colour x lux)
#define SET_SUN    uScene.fake[2].rgb   // SetFakeLit SunColor
#define SET_AMB    uScene.fake[2].w     // SetFakeLit Ambient (0.15 x warlok.XR.FakeAmbient)
#define POOL_COL   uScene.fake[3].rgb   // SetFakeLit PoolColor (spot colour x 0.6)
#define POOL_R     uScene.fake[3].w     // SetFakeLit PoolRadius (m)

float uePow(float b, float e) { return b <= 2.98e-8 ? 0.0 : pow(b, e); }

// Unreal's Fresnel node: pow(|1 - max(0, N.V)|, exp) * (1 - f0) + f0.
float UEFresnel(vec3 N, vec3 V, float e, float f0) {
    return pow(max(abs(1.0 - max(0.0, dot(N, V))), 1e-4), e) * (1.0 - f0) + f0;
}

// Sky irradiance / pi from the sky light's SH, L0 + L1 only like Unreal's mobile GetSkySHDiffuseSimple and the
// SkySH0..2 rows UpdateFakeLight packs (spec section 15).
vec3 SkySH(vec3 n) {
    vec3 r = uScene.sh9[0].rgb + uScene.sh9[1].rgb * n.y + uScene.sh9[2].rgb * n.z + uScene.sh9[3].rgb * n.x;
    return max(r, vec3(0.0)) * uScene.envParams.y;
}

// Unreal's cube from a long-lat image (spec section 0): u = 0.5 + atan2(W.x, -W.y) / 2pi, v = acos(W.z) / pi for an
// Unreal direction W; engine (x, y, z) = Unreal (-x, z, -y), so W = (-d.x, -d.z, d.y).
vec2 EnvDirToUV(vec3 d) {
    vec3 W = normalize(vec3(-d.x, -d.z, d.y));
    return vec2(0.5 + atan(W.x, -W.y) / (2.0 * PI), acos(clamp(W.z, -1.0, 1.0)) / PI);
}

// A mip of Unreal's 512-face cube covers what a lat-long twice as wide does at the same mip, and ours is 1024 wide
// (one mip coarser than 2048): lat-long mip = cube mip - 1.
vec3 SampleEnvCubeMip(vec3 dir, float cube_mip) {
    if (uScene.envParams.z < 0.5) return SkySH(dir);
    float lod = clamp(cube_mip - 1.0, 0.0, max(uScene.envParams.x - 1.0, 0.0));
    return textureLod(uEnvMap, EnvDirToUV(dir), lod).rgb;
}

// Tangent-space normal from a TC_NORMALMAP texture: xy from RG, z rebuilt (Unreal ignores B). The exported PNGs are
// the OpenGL-convention sources (green up), which is the glTF tangent frame's convention.
vec3 SurfaceNormal(vec2 uv) {
    vec3 N = normalize(vWorldNormal);
    if (!gl_FrontFacing) N = -N;
    if ((uMat.info.z & 2) != 0) {
        vec3 T = normalize(vWorldTangent.xyz - N * dot(N, vWorldTangent.xyz));
        vec3 B = cross(N, T) * vWorldTangent.w;
        vec2 xy = texture(tNormal, uv).rg * 2.0 - 1.0;
        vec3 tn = vec3(xy, sqrt(clamp(1.0 - dot(xy, xy), 0.0, 1.0)));
        N = normalize(T * tn.x + B * tn.y + N * tn.z);
    }
    return N;
}

// Unreal's Noise node, function GradientALU (spec section 0), transcribed from Random.ush / Common.ush so the board's
// marble matches Unreal's vein for vein: Rand3DPCG16, MGradient, NoiseSeeds (primes 19, 47, 101), PerlinRamp weights.
uvec3 Rand3DPCG16(ivec3 p) {
    uvec3 v = uvec3(p);
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    return v >> 16u;
}

float MGradientW(int seed, vec3 off) {
    uint r = Rand3DPCG16(ivec3(seed, 0, 0)).x;
    vec3 dir = vec3(uvec3(r) & uvec3(0x8000u, 0x4000u, 0x2000u)) * vec3(1.0 / 16384.0, 1.0 / 8192.0, 1.0 / 4096.0) - 1.0;
    return dot(dir, off);
}

float GradientNoise3D_ALU(vec3 v) {
    vec3 fv = fract(v);
    vec3 iv = floor(v);
    float s000 = dot(iv, vec3(19.0, 47.0, 101.0));
    float s100 = s000 + 19.0, s010 = s000 + 47.0, s110 = s100 + 47.0;
    float s001 = s000 + 101.0, s101 = s100 + 101.0, s011 = s010 + 101.0, s111 = s110 + 101.0;
    float r000 = MGradientW(int(s000), fv - vec3(0, 0, 0));
    float r100 = MGradientW(int(s100), fv - vec3(1, 0, 0));
    float r010 = MGradientW(int(s010), fv - vec3(0, 1, 0));
    float r110 = MGradientW(int(s110), fv - vec3(1, 1, 0));
    float r001 = MGradientW(int(s001), fv - vec3(0, 0, 1));
    float r101 = MGradientW(int(s101), fv - vec3(1, 0, 1));
    float r011 = MGradientW(int(s011), fv - vec3(0, 1, 1));
    float r111 = MGradientW(int(s111), fv - vec3(1, 1, 1));
    vec3 w = fv * fv * fv * (fv * (fv * 6.0 - 15.0) + 10.0);
    float i = mix(mix(r000, r100, w.x), mix(r010, r110, w.x), w.y);
    float j = mix(mix(r001, r101, w.x), mix(r011, r111, w.x), w.y);
    return mix(i, j, w.z);
}

// MaterialExpressionNoise for a world-space (LWC) input: Unreal first mirrors and repeats the position every 65536 uu
// (abs(65536 x frac(P / 65536)), frac always positive), then scales; LevelScale 2, no turbulence, no filtering.
float UENoise(vec3 P, float scale, int levels, float lo, float hi) {
    if (uScene.probe.x > 0.5) return mix(lo, hi, 0.5);   // the perf probe: the noise's cost, measured by leaving it out
    P = abs(65536.0 * fract(P / 65536.0)) * scale;
    float o = 0.0, k = 1.0;
    for (int i = 0; i < levels; ++i) { o += GradientNoise3D_ALU(P) * k; P *= 2.0; k *= 0.5; }
    return mix(lo, hi, o * 0.5 + 0.5);
}

// The fragment's position in Unreal's world (uu), for the materials that map by it.
vec3 UEWorldPos() { return (uScene.ueFromWorld * vec4(vWorldPos, 1.0)).xyz; }
// An Unreal world direction in engine space.
vec3 UEToEngineDir(vec3 d) { return normalize(transpose(mat3(uScene.ueFromWorld)) * d); }

// Unreal's SmoothStep node (Min may equal Max) and its Sine node with Period 1 (an argument in turns).
float ueSmooth(float lo, float hi, float x) {
    float t = clamp((x - lo) / max(hi - lo, 1e-6), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}
float sinT(float turns) { return sin(6.28318530718 * turns); }
// setup_fx_content.py G.wave: 1 + amount x sin(2 pi (t x speed + phase)).
float fxWave(float t, float speed, float amount, float phase) { return 1.0 + sinT(t * speed + phase) * amount; }
// A TC_NORMALMAP sample as Unreal's Normal sampler returns it: xy from RG, z rebuilt.
vec3 unpackN(vec4 t) { vec2 xy = t.rg * 2.0 - 1.0; return vec3(xy, sqrt(clamp(1.0 - dot(xy, xy), 0.0, 1.0))); }
// A tangent-space normal (unnormalised, as a graph builds it) on the surface.
vec3 TangentToWorld(vec3 tn) {
    vec3 N = normalize(vWorldNormal);
    if (!gl_FrontFacing) N = -N;
    vec3 T = normalize(vWorldTangent.xyz - N * dot(N, vWorldTangent.xyz));
    vec3 B = cross(N, T) * vWorldTangent.w;
    return normalize(T * tn.x + B * tn.y + N * tn.z);
}

// setup_fx_content.py polar(): ellipse-normalised polar coordinates on the tile UVs round (CentreU, CentreV).
// Returns x, y, r; cs / sn the axis.
vec3 fxPolar(vec2 uv, int iCU, out float cs, out float sn) {
    vec2 dv = uv - vec2(SP(iCU), SP(iCU + 1));
    float ang = SP(iCU + 2) * (PI / 180.0);
    cs = cos(ang); sn = sin(ang);
    float x = dv.x * cs + dv.y * sn;
    float y = (dv.y * cs - dv.x * sn) / SP(iCU + 3);
    return vec3(x, y, sqrt(x * x + y * y));
}

// setup_fx_content.py star_layer(): twinkling 4-point stars from a hash grid in tile-local cm. iCell / iDens / iLen
// index the layer's own StarCell / StarDensity / StarLen; StarThin 23, TwinkleSpeed 24, TwinklePow 25, StarMin 26.
float fxStarLayer(vec2 lp, float t, int iCell, int iDens, int iLen, vec2 seed) {
    vec2 cp = lp / SP(iCell);
    vec2 cell = floor(cp);
    vec2 f = fract(cp);
    float h = fract(sin(dot(cell, seed)) * 43758.5453);
    float h2 = fract(h * 7.13 + 0.17), h3 = fract(h * 31.7 + 0.53);
    float dens = SP(iDens);
    float on = ueSmooth(1.0 - dens, 1.02 - dens, h);
    vec2 p = f - 0.5 - (vec2(h2, h3) - 0.5) * 0.5;
    vec2 a = abs(p);
    float sl = SP(iLen) * mix(0.45, 1.0, h2);
    float sw = sl * SP(23);
    float rays = clamp(1.0 - a.x / sl, 0.0, 1.0) * clamp(1.0 - a.y / sw, 0.0, 1.0)
               + clamp(1.0 - a.y / sl, 0.0, 1.0) * clamp(1.0 - a.x / sw, 0.0, 1.0);
    float sc = clamp(1.0 - length(p) / (sl * 0.3), 0.0, 1.0);
    float star = (rays * rays + sc * sc) * on;
    float tw = uePow(clamp(sinT(t * SP(24) * (h3 + 0.5) + h2) * 0.5 + 0.5, 0.0, 1.0), SP(25));
    return star * mix(SP(26), 1.0, tw) * mix(0.35, 1.0, h3);
}

// Unreal DefaultLit BxDF as M_XRTileFakeLit writes it (spec section 11).
vec3 UEBxDF(vec3 N, vec3 V, vec3 L, vec3 E, vec3 Diff, vec3 Spec, float a2, float a, float NoV) {
    vec3 H = normalize(V + L);
    float NoL = clamp(dot(N, L), 0.0, 1.0), NoH = clamp(dot(N, H), 0.0, 1.0), VoH = clamp(dot(V, H), 0.0, 1.0);
    float d = (NoH * a2 - NoH) * NoH + 1.0;
    float D = a2 / (PI * d * d);
    float Vis = 0.5 / (NoL * (NoV * (1.0 - a) + a) + NoV * (NoL * (1.0 - a) + a) + 1e-5);
    float Fc = pow(1.0 - VoH, 5.0);
    vec3 F = clamp(50.0 * Spec.g, 0.0, 1.0) * Fc + (1.0 - Fc) * Spec;
    return E * (NoL * (Diff / PI + min(D * Vis, 2048.0) * F));
}

// The chandelier spot as M_XRTileFakeLit lights it: Unreal's inverse square (uu as cm, rescaled into the engine's
// intensity at 1 m), its radius window and the cone.
vec3 LampIrradiance(vec3 P, out vec3 L) {
    vec3 toL = uScene.lampPos.xyz - P;
    float d2 = max(dot(toL, toL), 1e-6);
    L = toL * inversesqrt(d2);
    float r = max(uScene.lampPos.w, 1e-3);
    float q = d2 / (r * r);
    float w = clamp(1.0 - q * q, 0.0, 1.0);
    float c = clamp((dot(L, -uScene.lampDir.xyz) - uScene.lampDir.w) / max(uScene.lampColor.w - uScene.lampDir.w, 1e-4), 0.0, 1.0);
    return uScene.lampColor.rgb * (w * w * c * c / d2);
}

// M_XRTileFakeLit (spec section 11): sun, the spot, sky SH diffuse, a roughness-blurred cube reflection fading to the
// sky SH for rough surfaces, EnvBRDFApprox. lamp_spec scales the spot's specular (1 for the fake-lit props; the lit
// path's warlok.XR.LampSpecular 0.4 for engine-lit figures).
vec3 TileFakeLitS(vec3 base, vec3 N, vec3 V, float rough, float metal, float specular, float lamp_spec, float sun_vis);
vec3 TileFakeLit(vec3 base, vec3 N, vec3 V, float rough, float metal, float specular, float lamp_spec) {
    return TileFakeLitS(base, N, V, rough, metal, specular, lamp_spec, 1.0);
}
// sun_vis: the sun's shadow (the board under the pieces, Unreal's one CSM cascade).
vec3 TileFakeLitS(vec3 base, vec3 N, vec3 V, float rough, float metal, float specular, float lamp_spec, float sun_vis) {
    vec3 Spec = mix(vec3(0.08 * specular), base, metal);
    vec3 Diff = base * (1.0 - metal);
    float Ro = max(rough, 0.02), a = Ro * Ro, a2 = a * a;
    float NoV = clamp(abs(dot(N, V)) + 1e-5, 0.0, 1.0);
    vec3 R = 2.0 * dot(N, V) * N - V;

    vec3 sum = vec3(0.0);
    if (SUN_ON > 0.5) sum += UEBxDF(N, V, normalize(SUN_DIR), SUN_LIGHT, Diff, Spec, a2, a, NoV) * sun_vis;
    vec3 L;
    vec3 E = LampIrradiance(vWorldPos, L);
    vec3 lampD = UEBxDF(N, V, L, E, Diff, vec3(0.0), a2, a, NoV);
    vec3 lampS = UEBxDF(N, V, L, E, vec3(0.0), Spec, a2, a, NoV);
    sum += lampD + lampS * lamp_spec;

    vec4 r4 = Ro * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
    float a004 = min(r4.x * r4.x, exp2(-9.28 * NoV)) * r4.x + r4.y;
    vec2 AB = vec2(-1.04, 1.04) * a004 + r4.zw;
    AB.y *= clamp(50.0 * Spec.g, 0.0, 1.0);
    float mip = max(0.0, 7.5 + 1.2 * log2(max(rough, 0.02)));     // ReflMipTop 7.5 on the 512 cube
    vec3 reflC = SampleEnvCubeMip(R, mip);
    vec3 Rf = mix(reflC, SkySH(R), clamp((Ro - 0.1) * 1.6, 0.0, 1.0));  // ReflBlurStart 0.1, ReflBlurSlope 1.6
    return sum + (Diff * SkySH(N) + Rf * (Spec * AB.x + AB.y));
}

void main() {
#ifdef WARLOK_FAMILY
    // A module for one material family (render/CMakeLists.txt): every other family's code folds away when it is compiled.
    const int fam = WARLOK_FAMILY;
#else
    int fam = uMat.info.x;
#endif
    int blend = uMat.info.y;
    vec3 tint = uMat.tint.rgb;
    vec3 V = normalize(uScene.eyePos[vViewIdx].xyz - vWorldPos);
    vec3 col = vec3(0.0);
    float alpha = 1.0;

    if (fam == F_DUELSMOKE || fam == F_DUELFLOOR) {
        // 8: smoke(tiles, speed) = T_XRSmoke.r at uv0 x tiles + time x speed (Panner, game time).
        float t = uScene.params.x;
        if (fam == F_DUELSMOKE) {
            // 8a: Color x (Base + Amount ab) x mix(Top, 1, v^2) + backdrop x BackTint x BackAmt x (1 - Veil ab).
            float a = texture(tAux, vUV0 * uMat.s1.z + t * vec2(0.006, 0.0015)).r;
            float b = texture(tAux, vUV0 * uMat.s1.w + t * vec2(-0.004, 0.0025)).r;
            float ab = a * b;
            vec3 smk = tint * (uMat.s0.y + uMat.s0.x * ab) * mix(uMat.s0.z, 1.0, vUV0.y * vUV0.y);
            vec3 back = texture(tBase, vUV0 * vec2(uMat.s1.x, 1.0)).rgb * uMat.color1.rgb * uMat.s1.y;
            col = smk + back * (1.0 - clamp(uMat.s0.w * ab, 0.0, 1.0));
        } else {
            // 8b: translucent marble x Tint x Bright x smoke, opacity a radial fade from the plane's centre.
            vec3 f = texture(tBase, vUV0 * uMat.s0.x).rgb * tint * uMat.s0.y;
            float s = texture(tAux, vUV0 * uMat.s1.y + t * vec2(0.003, 0.001)).r * uMat.s0.z + uMat.s0.w;
            col = f * s;
            alpha = uePow(clamp((1.0 - 2.0 * distance(vUV0, vec2(0.5))) * uMat.s1.x, 0.0, 1.0), 1.5);
        }
    } else if (fam == F_HALLBAKED) {
        // 7a / 7b: unlit BaseTex (UV0) x Tint x LightTex (UV1, sRGB) x LMScale. Masked: BaseTex.r x 14 >= 0.5.
        vec4 b = texture(tBase, vUV0);
#ifdef WARLOK_DISCARD
        if (blend == B_MASKED && b.r * 14.0 < 0.5) discard;
#endif
        col = b.rgb * tint * texture(tLight, vUV1).rgb * uMat.s1.x;
    } else if (fam == F_HALLBAKEDREFL) {
        // 7g: the baked colour plus the cube reflection along the vertex normal, Fresnel(5, BaseReflectFraction),
        // tinted, scaled by ReflStrength and by the baked light.
        vec3 light = texture(tLight, vUV1).rgb * uMat.s1.x;
        vec3 N = normalize(vWorldNormal);
        if (!gl_FrontFacing) N = -N;
        vec3 R = -V + 2.0 * dot(N, V) * N;
        float fr = UEFresnel(N, V, 5.0, uMat.s1.z);
        col = texture(tBase, vUV0).rgb * tint * light
            + SampleEnvCubeMip(R, 0.0) * uMat.color1.rgb * fr * uMat.s1.y * light;
    } else if (fam == F_HALLVC) {
        // 7c: unlit BaseTex x Tint x pow(vertex colour, 2.2) x LMScale.
        vec3 vc = vec3(uePow(vColor.r, 2.2), uePow(vColor.g, 2.2), uePow(vColor.b, 2.2));
        col = texture(tBase, vUV0).rgb * tint * vc * uMat.s1.x;
    } else if (fam == F_HALLGLASS) {
        // 7d: opaque unlit BaseTex x Tint x Strength.
        col = texture(tBase, vUV0).rgb * tint * uMat.s1.y;
    } else if (fam == F_HALLGLOW) {
        // 7e: additive BaseTex (linear) x Tint x vertex colour R x Strength.
        col = texture(tBase, vUV0).rgb * tint * vColor.r * uMat.s1.y;
    } else if (fam == F_ADDGLOW) {
        // 14 / 12b: additive sprites Tex x Brightness x Tint; realm glows BaseTex.r x vertex R x Color x Intensity.
        vec4 b = texture(tBase, vUV0);
        col = b.rgb * tint * uMat.s1.y;
        if ((uMat.info.w & 4) != 0) col = vec3(b.r * vColor.r) * tint * uMat.s1.y;   // 12b M_XRRealmGlow
        if (blend != B_ADDITIVE) { alpha = b.a; }   // M_XRSprite: premultiplied composite
    } else if (fam == F_GLOW) {
        // 6: M_WarlokGlow, unlit Color x Glow (a runtime pulse multiplies Glow: DrawItem::glow_scale).
        col = tint * uMat.s1.y * (uPush.pbrParams.x > 0.0 ? uPush.pbrParams.x : 1.0);
    } else if (fam == F_XRSET) {
        // 10: M_XRSetFakeLit. Its own ReflStrength 0.35, SpecPower 24, SpecStrength 0.5; from the replaced M_XRSet
        // instance: BaseTex, NormalTex, RoughTex, Tint, UVScale, Roughness.
        vec2 uv = vUV0 * (uMat.s2.x > 0.0 ? uMat.s2.x : 1.0);
        vec3 alb = texture(tBase, uv).rgb * tint;
        vec3 N = SurfaceNormal(uv);
        vec3 sunDir = normalize(SUN_DIR);
        vec2 dp = vWorldPos.xz - uScene.lampPos.xz;      // the pool is centred under the chandelier (Unreal XY)
        float pool = clamp(1.0 - length(dp) / max(POOL_R, 1e-3), 0.0, 1.0);
        vec3 light = vec3(SET_AMB) + SET_SUN * clamp(dot(N, sunDir), 0.0, 1.0) + POOL_COL * pool * pool;
        vec3 R = 2.0 * dot(N, V) * N - V;
        float rough = texture(tRM, uv).r * uMat.s0.x;
        float om = 1.0 - rough;
        vec3 refl = SampleEnvCubeMip(R, 0.0) * UEFresnel(N, V, 5.0, 0.04) * 0.35 * om;
        float ex = 24.0 * om * om + 4.0;
        vec3 glint = uePow(clamp(dot(R, sunDir), 0.0, 1.0), ex) * 0.5 * SET_SUN * om;
        col = alb * light + refl + glint;
    } else if (fam == F_FIGURE) {
        // 13a, engine-lit: never shiny (roughness 0.6 + 0.4 x authored, metal x 0.25), spot specular x 0.4.
        vec4 b = texture(tBase, vUV0);
        vec3 N = SurfaceNormal(vUV0);
        vec3 rm = ((uMat.info.z & 4) != 0) ? texture(tRM, vUV0).rgb : vec3(1.0);
        float rough = clamp(rm.g * uMat.s0.x + uMat.s0.y, 0.0, 1.0);
        float metal = clamp(rm.b * uMat.s0.z, 0.0, 1.0);
        float rMin = uScene.params.y;
        rough = clamp(rMin + rough * (1.0 - rMin), rMin, 1.0);
        metal *= uScene.params.z;
        col = TileFakeLit(b.rgb * tint, N, V, rough, metal, 0.5, 0.4);
        float pulse = 1.0 + sin(6.2831853 * uScene.params.x * uMat.s2.z) * uMat.s2.y;
        col += texture(tAux, vUV0).rgb * uMat.color1.rgb * uMat.s1.w * pulse;
    } else if (fam == F_TILEMARBLE) {
        // 4: M_TileMarble, procedural in Unreal world space. Tint only picks ivory or black; engine-lit on the board.
        vec3 p = UEWorldPos() * uMat.s0.z;
        float warp = UENoise(p, 0.8, 3, -1.0, 1.0);
        vec3 q = p + warp * vec3(0.55, 0.39, 0.22) * uMat.s0.w;
        float t = clamp(1.5 * dot(tint, vec3(0.3, 0.59, 0.11)), 0.0, 1.0);
        float sharp = mix(uMat.s1.x, uMat.s1.y, t);
        float vein = uePow(clamp(1.0 - abs(UENoise(q, 1.0, 5, -1.0, 1.0)), 0.0, 1.0), sharp);
        float fine = uePow(clamp(1.0 - abs(UENoise(q, 3.7, 3, -1.0, 1.0)), 0.0, 1.0), uMat.s1.z);
        float fmask = fine * mix(uMat.s2.x, uMat.s2.y, t);
        float vmask = vein * uMat.s1.w;
        float cloud = UENoise(p, 2.2, 4, 0.0, 1.0);
        vec3 base = mix(uMat.x[3].rgb, uMat.x[0].rgb, t) * mix(0.88, 1.06, cloud);
        vec3 c1 = mix(base, mix(uMat.x[5].rgb, uMat.x[2].rgb, t), fmask);
        vec3 bc = mix(c1, mix(uMat.x[4].rgb, uMat.x[1].rgb, t), vmask);
        vec3 N = normalize(vWorldNormal);
        if (!gl_FrontFacing) N = -N;
        float rough = clamp(uMat.s0.x + vmask * 0.08, 0.015625, 1.0);
        col = TileFakeLitS(bc, N, V, rough, 0.0, uMat.s0.y, 0.4, EvalShadowPCF(vWorldPos, N));
        col += vmask * uMat.color1.rgb * uMat.color1.w;
    } else if (fam == F_TILETOPWORLD) {
        // 5: M_TileTopWorldV2, textures mapped by Unreal world XY; its normal map is in world space (not tangent).
        vec2 uv = UEWorldPos().xy * uMat.s2.x;
        vec3 bc = texture(tBase, uv).rgb * tint;
        vec3 N = normalize(vWorldNormal);
        if (!gl_FrontFacing) N = -N;
        if ((uMat.info.z & 2) != 0) {
            vec2 xy = texture(tNormal, uv).rg * 2.0 - 1.0;
            vec3 nw = vec3(xy, sqrt(clamp(1.0 - dot(xy, xy), 0.0, 1.0)));
            N = UEToEngineDir(nw);
        }
        float rough = clamp(texture(tRM, uv).r * uMat.s0.x, 0.015625, 1.0);
        col = TileFakeLitS(bc, N, V, rough, 0.0, uMat.s0.w, 0.4, EvalShadowPCF(vWorldPos, N));
    } else if (fam == F_TILE3DEMISSIVE) {
        // 3: M_Tile3D_Emissive. Scalars RoughScale, RoughAdd, MetalScale, EmissiveStrength, PanU, PanV, PulseSpeed,
        // PulseAmount, NoisePanX, NoisePanY, NoiseScale, NoiseAmount; colours Tint, EmissiveColor.
        float t = uScene.params.x;
        vec3 N = SurfaceNormal(vUV0);
        vec3 rm = ((uMat.info.z & 4) != 0) ? texture(tRM, vUV0).rgb : vec3(1.0, 0.7, 0.0);
        float rough = clamp(rm.g * SP(0) + SP(1), 0.015625, 1.0);
        float metal = clamp(rm.b * SP(2), 0.0, 1.0);
        col = TileFakeLitS(texture(tBase, vUV0).rgb * VP(0), N, V, rough, metal, 0.5, 0.4, EvalShadowPCF(vWorldPos, N));
        vec3 e = texture(tAux, vUV0 + t * vec2(SP(4), SP(5))).rgb;
        float pulse = 1.0 + sinT(t * SP(6)) * SP(7);
        float n = UENoise((UEWorldPos() + t * vec3(SP(8), SP(9), 0.0)) * SP(10), 1.0, 3, 0.0, 1.0);
        col += e * VP(1) * SP(3) * pulse * mix(1.0, 2.0 * n, SP(11));
    } else if (fam == F_FXLAVA) {
        float t = uScene.params.x;
        vec2 uv = vUV0;
        vec3 base = texture(tBase, uv).rgb * VP(0);
        vec3 N = SurfaceNormal(uv);
        vec3 rm = ((uMat.info.z & 4) != 0) ? texture(tRM, uv).rgb : vec3(1.0, 0.7, 0.0);
        float rough = rm.g * SP(0) + SP(1);
        float metal = clamp(rm.b * SP(2), 0.0, 1.0);
        vec4 n1 = texture(tLight, uv * SP(3) + t * vec2(SP(4), SP(5)));
        vec4 n2 = texture(tLight, uv * (SP(3) * 1.9) + t * vec2(SP(6), SP(7)));
        vec2 off = (vec2(n1.r, n2.g) - 0.5) * SP(8);
        vec4 e = texture(tAux, uv + off);
        vec4 m = texture(tAux, uv);
        float heat = m.a * mix(1.0, n1.r + n2.g, SP(9));
        float crust = 1.0 - ueSmooth(SP(10), SP(11), heat);
        float core = ueSmooth(SP(12), SP(13), heat + n2.b * 0.4);
        float pulse = fxWave(t, SP(14), SP(15), n1.g * SP(16));
        vec3 glow = e.rgb * (1.0 - crust) + VP(1) * core;
        vec3 bc = mix(base, VP(2), crust * SP(18));
        rough = clamp(mix(rough, SP(19), crust), 0.015625, 1.0);
        col = TileFakeLitS(bc, N, V, rough, metal, 0.5, 0.4, EvalShadowPCF(vWorldPos, N));
        col += max(glow * SP(17) * pulse, vec3(0.0));
    } else if (fam == F_FXWATER) {
        float t = uScene.params.x;
        vec2 uv = vUV0;
        vec3 base = texture(tBase, uv).rgb * VP(0);
        vec3 nrm = ((uMat.info.z & 2) != 0) ? unpackN(texture(tNormal, uv)) : vec3(0.0, 0.0, 1.0);
        float tiling = SP(0);
        vec3 ra = unpackN(texture(tAux, uv * tiling + t * vec2(SP(1), SP(2))));
        vec3 rb = unpackN(texture(tAux, uv * (tiling * 1.73) + t * vec2(SP(3), SP(4))));
        vec2 rip = (ra.xy + rb.xy) * SP(5);
        vec3 N = TangentToWorld(vec3(nrm.xy + rip, nrm.z));
        float lum = dot(base, LUM);
        float depth = uePow(clamp(lum * SP(6), 0.0, 1.0), SP(7));
        vec3 c = mix(base, mix(VP(1), VP(2), depth), SP(8));
        float nz = texture(tLight, uv * SP(9) + t * vec2(SP(10), SP(11))).r;
        float foam = ueSmooth(SP(13), SP(14), lum + (nz - 0.5) * SP(12)) * SP(15);
        c = mix(c, VP(3), foam);
        float fres = UEFresnel(N, V, SP(16), 0.04) * SP(17);
        c = mix(c, VP(4), fres);
        float rough = clamp(mix(SP(21), SP(22), foam), 0.015625, 1.0);
        col = TileFakeLitS(c, N, V, rough, 0.0, SP(23), 0.4, EvalShadowPCF(vWorldPos, N));
        col += max(c * SP(18) + VP(4) * (fres * SP(19)) + VP(3) * (foam * SP(20)), vec3(0.0));
    } else if (fam == F_FXDISK) {
        float t = uScene.params.x;
        vec2 uv = vUV0;
        vec3 N = SurfaceNormal(uv);
        vec3 bc = texture(tBase, uv).rgb * VP(0) * SP(0);
        col = TileFakeLitS(bc, N, V, clamp(SP(1), 0.015625, 1.0), 0.0, 0.5, 0.4, EvalShadowPCF(vWorldPos, N));
        float cs, sn;
        vec3 pr = fxPolar(uv, 2, cs, sn);
        float x = pr.x, y = pr.y, r = pr.z;
        float inner = SP(6), outer = SP(7);
        float rn = clamp((r - inner) / (outer - inner), 0.0, 1.0);
        float th = atan(y, x) / (2.0 * PI);
        float b1 = sinT(th * SP(8) + rn * SP(9) - t * SP(10));
        float b2 = sinT(th * SP(11) + rn * SP(12) - t * SP(13));
        float band = uePow(clamp(mix((b1 + 1.0) * 0.5, (b2 + 1.0) * 0.5, SP(14)), 0.0, 1.0), SP(15));
        float a = t * SP(16);
        float x2 = x * cos(a) - y * sin(a);
        float y2 = (x * sin(a) + y * cos(a)) * SP(5);
        vec2 uvr = vec2(SP(2), SP(3)) + x2 * vec2(cs, sn) + y2 * vec2(-sn, cs);
        vec4 e = texture(tAux, uvr);
        float mid = SP(17);
        vec3 ramp = mix(VP(1), VP(2), ueSmooth(0.0, mid, rn));
        ramp = mix(ramp, VP(3), ueSmooth(mid, 1.0, rn));
        float inten = mix(SP(18), 1.0, uePow(1.0 - rn, SP(19)));
        float edge = (1.0 - ueSmooth(0.0, SP(20), rn)) * SP(21);
        float fade = 1.0 - ueSmooth(0.85, 1.0, (r - inner) / (outer - inner));
        float dmask = fade * mix(1.0, texture(tAux, uv).a, SP(22));
        vec3 lit = e.rgb * SP(23) + ramp * (band * SP(24)) + VP(1) * edge;
        float flick = 1.0 + sinT(t * SP(25)) * sinT(t * 3.7 + 0.27) * SP(26);
        col += max(lit * inten * (dmask * flick) * SP(27), vec3(0.0));
    } else if (fam == F_FXVOID) {
        // Unlit: VoidColor + the photon ring (+ fresnel rim) pulsing, and star glints sliding round it.
        float t = uScene.params.x;
        float cs, sn;
        vec3 pr = fxPolar(vUV0, 0, cs, sn);
        float rr = pr.z / SP(4);
        float w = SP(5);
        float ring = ueSmooth(1.0 - w, 1.0, rr) * (1.0 - ueSmooth(1.0, 1.0 + w, rr));
        vec3 Nv = normalize(vWorldNormal);
        if (!gl_FrontFacing) Nv = -Nv;
        float fres = UEFresnel(Nv, V, SP(6), 0.0) * SP(7);
        vec3 rim = VP(0) * ((ring + fres) * SP(10)) * fxWave(t, SP(8), SP(9), 0.0);
        float th = atan(pr.y, pr.x) / (2.0 * PI);
        float gl = uePow(clamp(sinT(th * SP(11) - t * SP(12)) * 0.5 + 0.5, 0.0, 1.0), SP(13)) * ring * SP(14);
        col = max(VP(2) + rim + VP(1) * gl, vec3(0.0));
    } else if (fam == F_FXGLOWPULSE) {
        float t = uScene.params.x;
        vec2 uv = vUV0;
        vec3 N = SurfaceNormal(uv);
        vec3 rm = ((uMat.info.z & 4) != 0) ? texture(tRM, uv).rgb : vec3(1.0, 0.7, 0.0);
        float rough = clamp(rm.g * SP(0) + SP(1), 0.015625, 1.0);
        float metal = clamp(rm.b * SP(2), 0.0, 1.0);
        col = TileFakeLitS(texture(tBase, uv).rgb * VP(0), N, V, rough, metal, 0.5, 0.4, EvalShadowPCF(vWorldPos, N));
        vec4 e = texture(tAux, uv);
        vec3 c = mix(e.rgb, VP(1) * e.a, SP(3));
        float crawl = mix(1.0, texture(tLight, uv * SP(4) + t * vec2(SP(5), SP(6))).r * 2.0, SP(7));
        float pulse = fxWave(t, SP(8), SP(9), 0.0);
        float h = fract(sin(floor(t * SP(10)) * 12.9898) * 43758.5453);
        float flash = ueSmooth(SP(11), SP(11) + 0.01, h);
        float flick = mix(1.0 - SP(12), 1.0 + SP(13), flash);
        col += max(c * SP(14) * (pulse * flick) * crawl, vec3(0.0));
    } else if (fam == F_FXHIGHLIGHT) {
        // Additive frame (Round 0) or ring (Round 1) on the board's plane markers, ALU only.
        float t = uScene.params.x;
        vec2 cuv = vUV0 - 0.5;
        vec2 q = abs(cuv) * 2.0;
        float rnd = SP(0);
        float d = mix(1.0 - max(q.x, q.y), 1.0 - sqrt(dot(q, q)), rnd);
        float inset = SP(1), w = SP(2);
        float ad = abs(d - inset);
        float core = clamp(1.0 - ad / w, 0.0, 1.0); core *= core;
        float halo = clamp(1.0 - ad / (w * SP(3)), 0.0, 1.0); halo = halo * halo * SP(4);
        float inside = ueSmooth(inset - w, inset, d);
        float inner = (1.0 - ueSmooth(inset, inset + SP(5), d)) * inside * SP(6);
        float centre = inside * SP(7);
        float corner = ueSmooth(1.0 - SP(8), 1.04 - SP(8), min(q.x, q.y)) * (1.0 - rnd);
        float cb = 1.0 + corner * SP(9);
        float th = atan(cuv.y, cuv.x) / (2.0 * PI);
        float sweep = 1.0 + uePow(clamp(sinT(th - t * SP(10)) * 0.5 + 0.5, 0.0, 1.0), SP(11)) * SP(12);
        float line = (core + halo) * cb * sweep;
        float edgefade = ueSmooth(0.0, inset * 0.6, d);
        vec3 c = VP(0) * ((line + inner + centre) * edgefade);
        float k = mix(1.0 - inset, (1.0 - inset) * 0.7071, rnd);
        vec2 a = abs(q - k);
        float sl = SP(13), sw = sl * SP(14);
        float rays = clamp(1.0 - a.x / sl, 0.0, 1.0) * clamp(1.0 - a.y / sw, 0.0, 1.0)
                   + clamp(1.0 - a.y / sl, 0.0, 1.0) * clamp(1.0 - a.x / sw, 0.0, 1.0);
        float sc = clamp(1.0 - length(a) / (sl * 0.22), 0.0, 1.0);
        float ph = dot(clamp(cuv * 10000.0, 0.0, 1.0), vec2(0.37, 0.71));
        float tw = uePow(clamp(sinT(t * SP(15) + ph) * 0.5 + 0.5, 0.0, 1.0), SP(16));
        float star = (rays * rays + sc * sc) * mix(SP(17), 1.0, tw) * SP(18);
        c += VP(1) * star;
        col = max(c * (SP(21) * SP(22) * fxWave(t, SP(19), SP(20), 0.0)), vec3(0.0));
    } else if (fam == F_FXSTARGROUND) {
        float t = uScene.params.x;
        vec2 uv = vUV0;
        vec3 base = texture(tBase, uv).rgb * VP(0);
        vec3 N = SurfaceNormal(uv);
        vec3 rm = ((uMat.info.z & 4) != 0) ? texture(tRM, uv).rgb : vec3(1.0, 0.7, 0.0);
        float rough = clamp(rm.g * SP(0) + SP(1), 0.015625, 1.0);
        float metal = clamp(rm.b * SP(2), 0.0, 1.0);
        vec4 e = texture(tAux, uv);
        float lum = dot(base, LUM);
        float satv = max(max(base.r, base.g), base.b) - min(min(base.r, base.g), base.b);
        float dark = (1.0 - ueSmooth(SP(3), SP(4), lum)) * (1.0 - ueSmooth(SP(5), SP(6), satv));
        float up = ueSmooth(SP(7), SP(8), normalize(vWorldNormal).y);
        float ground = dark * up * clamp(1.0 - dot(e.rgb, LUM) * 4.0, 0.0, 1.0);
        vec3 bc = mix(base, VP(1), ground * SP(9));
        col = TileFakeLitS(bc, N, V, rough, metal, 0.5, 0.4, EvalShadowPCF(vWorldPos, N));
        // tile-local position (cm): the fragment less the object's origin, in Unreal's world
        vec2 lp = UEWorldPos().xy - (uScene.ueFromWorld * vec4(vObjPos, 1.0)).xy;
        vec4 nz = texture(tLight, lp * SP(10) + t * vec2(SP(11), SP(12)));
        vec3 neb = mix(VP(2), VP(3), nz.g) * uePow(clamp(nz.r, 0.0, 1.0), SP(13));
        vec2 hole = lp - vec2(SP(14), SP(15));
        float rcm = length(hole);
        float radial = 1.0 - ueSmooth(SP(16), SP(17), rcm);
        neb *= mix(SP(18), 1.0, radial) * SP(19);
        float star = fxStarLayer(lp, t, 20, 21, 22, vec2(12.9898, 78.233))
                   + fxStarLayer(lp, t, 27, 28, 29, vec2(39.3468, 11.135)) * SP(30);
        vec3 starc = VP(4) * SP(31);
        float r0 = SP(32), r1 = SP(33);
        float ring = ueSmooth(r0 - 3.0, r0, rcm) * (1.0 - ueSmooth(r1, r1 + 5.0, rcm));
        float drn = clamp((rcm - r0) / (r1 - r0), 0.0, 1.0);
        float dth = atan(hole.y, hole.x) / (2.0 * PI);
        float db1 = sinT(dth * 2.0 + drn * SP(34) - t * SP(35));
        float db2 = sinT(dth * 3.0 + drn * 3.0 - t * SP(36));
        float dband = uePow(clamp(mix((db1 + 1.0) * 0.5, (db2 + 1.0) * 0.5, 0.35), 0.0, 1.0), 1.6);
        vec3 dcol = mix(VP(5), VP(6), ueSmooth(0.0, 1.0, drn));
        float dmask = ring * SP(37);
        vec3 disk = dcol * (0.3 + dband * 0.7) * dmask;
        float keep = clamp(1.0 - dmask, 0.0, 1.0);
        vec3 em = e.rgb * SP(40) * fxWave(t, SP(38), SP(39), 0.0);
        col += max(em + ground * ((neb + starc * star) * keep + disk), vec3(0.0));
    } else if (fam == F_REALMLIT) {
        // 12a, engine-lit with SelfLight as emissive (packed: s1.y = Intensity slot is unused here, s1.w).
        vec3 base = texture(tBase, vUV0).rgb * tint;
        vec3 N = SurfaceNormal(vUV0);
        col = TileFakeLit(base, N, V, uMat.s0.x, uMat.s0.z, uMat.s0.w, 0.4);
    } else {
        // 2 / 3 / 11: M_Tile3D (+ _Emissive) through M_XRTileFakeLit. RMTex: G = roughness, B = metal.
        vec4 b = texture(tBase, vUV0);
        vec3 N = SurfaceNormal(vUV0);
        vec3 rm = ((uMat.info.z & 4) != 0) ? texture(tRM, vUV0).rgb : vec3(1.0, 0.7, 0.0);
        float rough = clamp(rm.g * uMat.s0.x + uMat.s0.y, 0.0, 1.0);
        float metal = clamp(rm.b * uMat.s0.z, 0.0, 1.0);
        col = TileFakeLit(b.rgb * tint, N, V, rough, metal, 0.5, 1.0);
        if ((uMat.info.z & 16) != 0) col += texture(tAux, vUV0).rgb * uMat.color1.rgb * uMat.s1.w;
        if (blend == B_TRANSLUCENT) alpha = vColor.a;   // M_XRSetFade-style opacity from vertex alpha
    }

    // Additive output is (colour x opacity, 0) with ONE/ONE (spec section 0).
    if (blend == B_ADDITIVE) {
        col *= uPush.baseColor.a;
        alpha = 0.0;
    } else {
        alpha *= uPush.baseColor.a;
    }
    col *= uPush.baseColor.rgb;
    // The game's selection / hover glow on top (DrawItem rim).
    if (uPush.rimEmissive.w != 0.0) {   // most draws have none: nothing to add, and no power to raise for it
        float rim = pow(clamp(1.0 - max(dot(normalize(vWorldNormal), V), 0.0), 0.0, 1.0), 4.5);
        col += uPush.rimEmissive.rgb * rim * uPush.rimEmissive.w;
    }

    outColor = vec4(clamp(col, 0.0, 1.0), clamp(alpha, 0.0, 1.0));
}
