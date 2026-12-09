#version 450
// Bloom, upsample step (dual-filter tent: four edge taps x1, four diagonal taps x2), plus the downsampled level of
// this size, so every level adds to the glow (wide and near). Own code (GPL-3.0-or-later).
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(set = 0, binding = 1) uniform sampler2D level;  // the same-size level of the down chain
layout(push_constant) uniform PC { vec4 a; vec4 b; vec4 c; vec4 d; } pc;   // a: input size, tex size
vec3 pick(vec2 p) { return texture(tex, clamp(p, vec2(0.5), pc.a.xy - vec2(0.5)) / pc.a.zw).rgb; }
void main() {
    vec2 p = uv * pc.a.xy;
    vec3 s = pick(p + vec2(-2.0, 0.0)) + pick(p + vec2(2.0, 0.0)) + pick(p + vec2(0.0, -2.0)) + pick(p + vec2(0.0, 2.0));
    s += 2.0 * (pick(p + vec2(-1.0, -1.0)) + pick(p + vec2(1.0, -1.0)) + pick(p + vec2(-1.0, 1.0)) + pick(p + vec2(1.0, 1.0)));
    outColor = vec4(s / 12.0 + texture(level, uv).rgb, 1.0);
}
