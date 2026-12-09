#version 450
// The last pass, into the window: debanding, chromatic aberration, sharpening, bloom, lens flare, colour grading, CRT,
// vignette, film grain. Own code (GPL-3.0-or-later). The sharpening is
// contrast-adaptive in the manner of AMD FidelityFX CAS (MIT): stronger where local contrast is low, so edges do not
// ring.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D img;      // the scaled picture, one texel per output pixel
layout(set = 0, binding = 1) uniform sampler2D bloom;
layout(push_constant) uniform PC {
    vec4 a;     // img size, img tex size
    vec4 b;     // sharpen 0..1, bloom strength, vibrance, contrast
    vec4 c;     // crt mode (0 off, 1 scanlines, 2 scanlines + mask), source height, vignette, grain seed
    vec4 d;     // bloom size, bloom tex size
    vec4 e;     // brightness (-1..1), contrast (-1..1), saturation (-1..1), gamma (1 = none)
    vec4 f;     // colour balance (rgb multipliers), filmic curve amount 0..1
    vec4 g;     // chromatic aberration (pixels at the edge), film grain amount, debanding threshold, lens flare strength
} pc;
float hash(vec2 q) { return fract(sin(dot(q, vec2(12.9898, 78.233))) * 43758.5453); }
vec3 at(vec2 p) { return texture(img, clamp(p, vec2(0.5), pc.a.xy - vec2(0.5)) / pc.a.zw).rgb; }
void main() {
    vec2 p = uv * pc.a.xy;
    vec2 pc0 = floor(p) + 0.5;
    vec3 c = at(pc0);
    if (pc.g.z > 0.0) {   // debanding: where four samples around differ from this one by less than a step, take their mean
        float r = (pc.a.y / max(pc.c.y, 1.0)) * 2.5 + 1.0;      // a few source pixels, at the output's scale
        float ang = hash(pc0) * 6.2831853;
        vec2 o = vec2(cos(ang), sin(ang)) * r;
        vec3 s0 = at(pc0 + o), s1 = at(pc0 - o), s2 = at(pc0 + vec2(-o.y, o.x)), s3 = at(pc0 + vec2(o.y, -o.x));
        vec3 avg = (s0 + s1 + s2 + s3) * 0.25;
        vec3 dmax = max(max(abs(s0 - c), abs(s1 - c)), max(abs(s2 - c), abs(s3 - c)));
        if (all(lessThan(dmax, vec3(pc.g.z))))
            c = avg + (hash(pc0 + 7.31) - 0.5) / 255.0;        // and a little noise, so new steps do not form
    }
    if (pc.g.x > 0.0) {   // chromatic aberration: red outwards, blue inwards, growing towards the edges
        vec2 dir = (uv - 0.5) * 2.0;
        vec2 o = dir * dot(dir, dir) * 0.5 * pc.g.x;
        c.r = at(pc0 + o).r;
        c.b = at(pc0 - o).b;
    }
    if (pc.b.x > 0.0) {
        vec3 n = at(pc0 + vec2(0, -1)), s = at(pc0 + vec2(0, 1)), e = at(pc0 + vec2(1, 0)), w = at(pc0 + vec2(-1, 0));
        vec3 mn = min(c, min(min(n, s), min(e, w))), mx = max(c, max(max(n, s), max(e, w)));
        vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, vec3(1e-4)), 0.0, 1.0));
        vec3 wt = -amp / mix(8.0, 5.0, pc.b.x);
        c = clamp((c + wt * (n + s + e + w)) / (1.0 + 4.0 * wt), 0.0, 1.0);
    }
    if (pc.b.y > 0.0) {
        vec2 bq = clamp(uv * pc.d.xy, vec2(0.5), pc.d.xy - vec2(0.5));
        vec3 bl = texture(bloom, bq / pc.d.zw).rgb * pc.b.y;
        c = 1.0 - (1.0 - c) * (1.0 - min(bl, vec3(1.0)));    // screen blend: never clips
    }
    if (pc.g.w > 0.0) {   // lens flare: the bright parts (the bloom chain) mirrored through the centre as tinted ghosts
        const float sc[4] = float[](1.0, 0.55, -0.4, 1.6);
        const vec3 tint[4] = vec3[](vec3(1.0, 0.8, 0.55), vec3(0.6, 0.85, 1.0), vec3(0.85, 1.0, 0.7), vec3(1.0, 0.65, 0.9));
        vec3 fl = vec3(0.0);
        for (int i = 0; i < 4; i++) {
            vec2 q = 0.5 + (0.5 - uv) * sc[i];
            float w = 1.0 - smoothstep(0.0, 0.75, length(q - 0.5));      // fades towards the edges
            vec2 bq = clamp(q * pc.d.xy, vec2(0.5), pc.d.xy - vec2(0.5));
            fl += texture(bloom, bq / pc.d.zw).rgb * tint[i] * w;
        }
        vec2 h = uv + normalize(0.5 - uv + 1e-5) * 0.3;                 // a halo ring
        vec2 hq = clamp(h * pc.d.xy, vec2(0.5), pc.d.xy - vec2(0.5));
        fl += texture(bloom, hq / pc.d.zw).rgb * vec3(0.9, 0.9, 1.0) * 0.5;
        // flares come from small bright lights: a broad bright area (a daylight sky) would mirror into a haze over the
        // whole picture, so the flare is divided by how much of the picture is bright (bloom at 9 points)
        float broad = 0.0;
        for (int i = 0; i < 9; i++) {
            vec2 sq = clamp(vec2(0.17 + 0.33 * float(i % 3), 0.17 + 0.33 * float(i / 3)) * pc.d.xy, vec2(0.5), pc.d.xy - vec2(0.5));
            broad += dot(texture(bloom, sq / pc.d.zw).rgb, vec3(0.2126, 0.7152, 0.0722));
        }
        fl /= 1.0 + 16.0 * broad * pc.g.w;
        c = 1.0 - (1.0 - c) * (1.0 - min(fl * pc.g.w, vec3(1.0)));
    }
    if (pc.b.z != 0.0 || pc.b.w != 0.0) {
        float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
        float sat = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
        c = mix(vec3(l), c, 1.0 + pc.b.z * (1.0 - sat));     // vibrance: lifts dull colours more than vivid ones
        c = clamp((c - 0.5) * (1.0 + pc.b.w) + 0.5, 0.0, 1.0);
    }
    if (pc.f.w > 0.0) {                                      // filmic: a soft shoulder, the shadows kept (a night race)
        vec3 t = c * c * (3.0 - 2.0 * c);
        c = mix(c, t, pc.f.w * smoothstep(0.25, 0.6, c));
    }
    c *= pc.f.rgb;                                           // colour balance (warm / cool)
    if (pc.e.z != 0.0) {
        float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
        c = mix(vec3(l), c, 1.0 + pc.e.z);
    }
    if (pc.e.y != 0.0)                                       // contrast around mid-grey; black and white stay
        c = clamp(c + pc.e.y * (c - 0.5) * 4.0 * c * (1.0 - c), 0.0, 1.0);
    // brightness: + lifts shadows more than highlights and black stays black (no grey veil); - scales down, so the
    // dark parts keep their steps (no crushed blacks)
    if (pc.e.x > 0.0)
        c = clamp(c + pc.e.x * 0.5 * (1.0 - c * 0.5) * smoothstep(0.0, 0.12, c), 0.0, 1.0);
    else if (pc.e.x < 0.0)
        c *= 1.0 + pc.e.x * 0.75;
    if (pc.e.w != 1.0 && pc.e.w > 0.0)
        c = pow(c, vec3(1.0 / pc.e.w));
    if (pc.c.x > 0.5) {
        float sy = uv.y * pc.c.y;
        float line = pow(sin(3.14159265 * fract(sy)), 0.7);  // 0 between source lines, 1 in their middle
        c *= mix(0.5, 1.12, line);
        if (pc.c.x > 1.5) {                                  // aperture-grille mask, one triad per 3 output pixels
            int k = int(mod(gl_FragCoord.x, 3.0));
            vec3 m = k == 0 ? vec3(1.0, 0.7, 0.7) : (k == 1 ? vec3(0.7, 1.0, 0.7) : vec3(0.7, 0.7, 1.0));
            c *= m * 1.25;
        }
    }
    if (pc.c.z > 0.0) {
        vec2 dd = uv - 0.5;
        c *= 1.0 - pc.c.z * dot(dd, dd) * 1.6;
    }
    if (pc.g.y > 0.0) {   // film grain: luminance noise that changes every refresh, strongest in the mid-tones
        float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
        float n = hash(floor(gl_FragCoord.xy) + vec2(pc.c.w * 17.0, pc.c.w * 31.0)) - 0.5;
        c += n * pc.g.y * (1.0 - abs(2.0 * l - 1.0) * 0.7);
    }
    outColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
