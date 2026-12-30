#version 450

// The benchmark's fill counter (desktop_main --bench-overdraw, Renderer::set_overdraw_mode): every pipeline's fragment shader
// is this one, blended ONE / ONE into a float target with each pipeline's own depth test and write. A fragment that passes
// the depth test when its draw is submitted adds its draw's weights, which is what a GPU that tests depth before shading
// (an Adreno's early-Z) shades: x = 1 a fragment, y = the modelled instructions of its material's shader / 1000, z = its
// texture samples, w = its transcendental operations. A blended draw adds for every covered fragment that passes the test.
layout(early_fragment_tests) in;

layout(push_constant) uniform PushData {
    mat4 model;
    vec4 baseColor;   // the weights (Renderer sets them in this mode)
    vec4 pbrParams;
    vec4 rimEmissive;
    vec4 extra;
} uPush;

layout(location = 0) out vec4 outColor;

void main() {
    outColor = uPush.baseColor;
}
