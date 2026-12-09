#version 450
// Bloom, downsample step (dual-filter / "Kawase" pattern: centre x4 + four diagonal half-texel taps). The first step
// keeps only the bright part (soft knee on the brightest channel). Own code (GPL-3.0-or-later).
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(push_constant) uniform PC { vec4 a; vec4 b; vec4 c; vec4 d; } pc;   // a: input size, tex size; b: threshold?, threshold, knee
vec3 pick(vec2 p) {
    vec2 q = clamp(p, vec2(0.5), pc.a.xy - vec2(0.5));
    vec3 c = texture(tex, q / pc.a.zw).rgb;
    if (pc.b.x > 0.5) {
        float br = max(c.r, max(c.g, c.b));
        float th = pc.b.y, kn = pc.b.z;
        float soft = clamp(br - th + kn, 0.0, 2.0 * kn);
        soft = soft * soft / (4.0 * kn + 1e-4);
        c *= max(soft, br - th) / max(br, 1e-4);
    }
    return c;
}
void main() {
    vec2 p = uv * pc.a.xy;                                   // input texel coordinates
    vec3 s = pick(p) * 4.0;
    s += pick(p + vec2(-1.0, -1.0)) + pick(p + vec2(1.0, -1.0)) + pick(p + vec2(-1.0, 1.0)) + pick(p + vec2(1.0, 1.0));
    outColor = vec4(s / 8.0, 1.0);
}
