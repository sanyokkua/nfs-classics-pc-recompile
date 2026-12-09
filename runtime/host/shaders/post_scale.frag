#version 450
// Scales the game's picture to the output rectangle. Own code (GPL-3.0-or-later).
// mode 0 nearest, 1 bilinear, 2 sharp bilinear (nearest to the largest whole multiple, then bilinear for the rest:
// crisp pixels without uneven widths).
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D tex;     // linear sampler
layout(push_constant) uniform PC { vec4 a; vec4 b; vec4 c; vec4 d; } pc;   // a: src size, tex size; b: mode, out size
void main() {
    vec2 src = pc.a.xy, texsz = pc.a.zw, outsz = pc.b.yz;
    int mode = int(pc.b.x + 0.5);
    vec2 t = uv * src;
    vec2 q;
    if (mode == 0) {
        q = floor(t) + 0.5;
    } else if (mode == 2) {
        vec2 k = max(floor(outsz / src), vec2(1.0));
        vec2 f = fract(t) - 0.5;
        vec2 r = 0.5 - 0.5 / k;
        q = floor(t) + 0.5 + (f - clamp(f, -r, r)) * k;
    } else {
        q = t;
    }
    q = clamp(q, vec2(0.5), src - vec2(0.5));               // no bleeding from outside the picture
    outColor = vec4(texture(tex, q / texsz).rgb, 1.0);
}
