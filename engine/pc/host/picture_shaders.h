// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The shaders of picture.mm, compiled when the program starts (before the menu).
#pragma once
static const char PICTURE_SHADERS[] = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Quad { float4 position [[position]]; float2 uv; };
struct Pass { float4 a, b, c, d, e, f, g; };
constexpr sampler smooth(filter::linear, address::clamp_to_edge);

// a triangle over the whole viewport; uv 0..1 over the picture, from the top left
vertex Quad quad_vertex(uint n [[vertex_id]])
{
    const float2 p = float2((n << 1) & 2, n & 2);
    return { float4(p.x * 2 - 1, 1 - p.y * 2, 0, 1), p };
}

// a.xy the texture's size, b the mode and the output size. Sharp bilinear: nearest to the largest whole multiple, then bilinear.
fragment float4 scale_fragment(Quad in [[stage_in]], texture2d<float> tex [[texture(0)]], constant Pass &p [[buffer(0)]])
{
    const float2 src = p.a.xy, t = in.uv * src;
    const int mode = int(p.b.x + 0.5);
    float2 q = t;
    if (mode == 0) q = floor(t) + 0.5;
    else if (mode == 2) {
        const float2 k = max(floor(p.b.yz / src), 1.0), f = fract(t) - 0.5, r = 0.5 - 0.5 / k;
        q = floor(t) + 0.5 + (f - clamp(f, -r, r)) * k;
    }
    q = clamp(q, float2(0.5), src - 0.5);
    return float4(tex.sample(smooth, q / src).rgb, 1);
}

static float3 pick(texture2d<float> tex, float2 p, float2 size) { return tex.sample(smooth, clamp(p, float2(0.5), size - 0.5) / size).rgb; }

// Bloom, one step down: the middle four times and four diagonal taps. The first step (b.x) keeps the bright part only: threshold b.y, knee b.z.
static float3 bright(float3 c, float4 b)
{
    if (b.x < 0.5) return c;
    const float br = max(c.r, max(c.g, c.b));
    float soft = clamp(br - b.y + b.z, 0.0, 2 * b.z);
    soft = soft * soft / (4 * b.z + 1e-4);
    return c * (max(soft, br - b.y) / max(br, 1e-4));
}
fragment float4 down_fragment(Quad in [[stage_in]], texture2d<float> tex [[texture(0)]], constant Pass &q [[buffer(0)]])
{
    const float2 z = q.a.xy, p = in.uv * z;
    float3 s = bright(pick(tex, p, z), q.b) * 4;
    for (int i = 0; i < 4; i++) s += bright(pick(tex, p + float2(i & 1 ? 1 : -1, i & 2 ? 1 : -1), z), q.b);
    return float4(s / 8, 1);
}
// one step up: four edge taps, four diagonal ones twice, and the level of this size
fragment float4 up_fragment(Quad in [[stage_in]], texture2d<float> tex [[texture(0)]], texture2d<float> level [[texture(1)]], constant Pass &q [[buffer(0)]])
{
    const float2 z = q.a.xy, p = in.uv * z;
    float3 s = pick(tex, p + float2(-2, 0), z) + pick(tex, p + float2(2, 0), z) + pick(tex, p + float2(0, -2), z) + pick(tex, p + float2(0, 2), z);
    for (int i = 0; i < 4; i++) s += 2 * pick(tex, p + float2(i & 1 ? 1 : -1, i & 2 ? 1 : -1), z);
    return float4(s / 12 + level.sample(smooth, in.uv).rgb, 1);
}

// Anti-aliasing of the finished picture in the manner of FXAA: finds edges by brightness and walks along them.
static float luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
fragment float4 fxaa_fragment(Quad in [[stage_in]], texture2d<float> img [[texture(0)]], constant Pass &q [[buffer(0)]])
{
    const float2 size = q.a.xy, p = floor(in.uv * size) + 0.5;
    const auto at = [&](float2 t) { return img.sample(smooth, t / size).rgb; };
    const auto L = [&](float2 t) { return luma(at(t)); };
    const float3 cM = at(p);
    const float lM = luma(cM), lN = L(p + float2(0, -1)), lS = L(p + float2(0, 1)), lW = L(p + float2(-1, 0)), lE = L(p + float2(1, 0));
    const float mn = min(lM, min(min(lN, lS), min(lW, lE))), mx = max(lM, max(max(lN, lS), max(lW, lE))), range = mx - mn;
    if (range < max(0.0312, mx * 0.125)) return float4(cM, 1);
    const float lNW = L(p + float2(-1, -1)), lNE = L(p + float2(1, -1)), lSW = L(p + float2(-1, 1)), lSE = L(p + float2(1, 1));
    const float avg = (2 * (lN + lS + lW + lE) + lNW + lNE + lSW + lSE) / 12;
    float sub = smoothstep(0.0, 1.0, clamp(abs(avg - lM) / range, 0.0, 1.0));
    sub = sub * sub * 0.75;
    const float eH = abs(lNW - 2 * lW + lSW) + 2 * abs(lN - 2 * lM + lS) + abs(lNE - 2 * lE + lSE);
    const float eV = abs(lNW - 2 * lN + lNE) + 2 * abs(lW - 2 * lM + lE) + abs(lSW - 2 * lS + lSE);
    const bool horz = eH >= eV;
    const float l1 = horz ? lN : lW, l2 = horz ? lS : lE, g1 = abs(l1 - lM), g2 = abs(l2 - lM);
    const bool first = g1 >= g2;
    const float grad = 0.25 * max(g1, g2), local = 0.5 * (lM + (first ? l1 : l2));
    const float2 step = horz ? float2(0, first ? -1 : 1) : float2(first ? -1 : 1, 0), along = horz ? float2(1, 0) : float2(0, 1), e = p + step * 0.5;
    const float steps[12] = { 1, 1, 1, 1, 1.5, 2, 2, 2, 2, 4, 8, 8 };
    float2 pN = e - along, pP = e + along;
    float dN = L(pN) - local, dP = L(pP) - local;
    bool doneN = abs(dN) >= grad, doneP = abs(dP) >= grad;
    for (int i = 1; i < 12 && !(doneN && doneP); i++) {
        if (!doneN) { pN -= along * steps[i]; dN = L(pN) - local; doneN = abs(dN) >= grad; }
        if (!doneP) { pP += along * steps[i]; dP = L(pP) - local; doneP = abs(dP) >= grad; }
    }
    const float distN = horz ? p.x - pN.x : p.y - pN.y, distP = horz ? pP.x - p.x : pP.y - p.y;
    float edge = 0;
    if ((lM - local < 0) != ((distN < distP ? dN : dP) < 0)) edge = 0.5 - min(distN, distP) / (distN + distP);
    return float4(at(p + step * max(edge, sub)), 1);
}

// The last pass, into the window. a: size; b: sharpen, bloom, vibrance; c: crt mode, source lines, vignette, grain seed; d: bloom size;
// e: brightness, contrast, saturation, gamma; f: colour balance, film curve; g: chromatic, grain, debanding threshold, flare
constant bool EFFECTS [[function_constant(0)]];           // off: the picture as it is, not one pixel changed
static float hash(float2 q) { return fract(sin(dot(q, float2(12.9898, 78.233))) * 43758.5453); }
fragment float4 final_fragment(Quad in [[stage_in]], texture2d<float> img [[texture(0)]], texture2d<float> bloom [[texture(1)]], constant Pass &q [[buffer(0)]])
{
    const float2 size = q.a.xy, uv = in.uv, at0 = floor(uv * size) + 0.5;
    const auto at = [&](float2 p) { return pick(img, p, size); };
    float3 c = at(at0);
    if (!EFFECTS) return float4(c, 1);
    const float3 grey = float3(0.2126, 0.7152, 0.0722);
    if (q.g.z > 0) {        // debanding: where four samples around differ by less than a step, their mean and a little noise
        const float r = (size.y / max(q.c.y, 1.0)) * 2.5 + 1, angle = hash(at0) * 6.2831853;
        const float2 o = float2(cos(angle), sin(angle)) * r;
        const float3 s0 = at(at0 + o), s1 = at(at0 - o), s2 = at(at0 + float2(-o.y, o.x)), s3 = at(at0 + float2(o.y, -o.x));
        const float3 most = max(max(abs(s0 - c), abs(s1 - c)), max(abs(s2 - c), abs(s3 - c)));
        if (all(most < q.g.z)) c = (s0 + s1 + s2 + s3) * 0.25 + (hash(at0 + 7.31) - 0.5) / 255;
    }
    if (q.g.x > 0) {        // red outwards, blue inwards, more towards the edges
        const float2 dir = (uv - 0.5) * 2, o = dir * dot(dir, dir) * 0.5 * q.g.x;
        c.r = at(at0 + o).r;
        c.b = at(at0 - o).b;
    }
    if (q.b.x > 0) {        // sharpening, stronger where the contrast is low, so edges do not ring
        const float3 n = at(at0 + float2(0, -1)), s = at(at0 + float2(0, 1)), e = at(at0 + float2(1, 0)), w = at(at0 + float2(-1, 0));
        const float3 mn = min(c, min(min(n, s), min(e, w))), mx = max(c, max(max(n, s), max(e, w)));
        const float3 weight = -sqrt(clamp(min(mn, 1 - mx) / max(mx, 1e-4), 0.0, 1.0)) / mix(8.0, 5.0, q.b.x);
        c = clamp((c + weight * (n + s + e + w)) / (1 + 4 * weight), 0.0, 1.0);
    }
    const float2 bs = q.d.xy;
    if (q.b.y > 0) c = 1 - (1 - c) * (1 - min(pick(bloom, uv * bs, bs) * q.b.y, 1.0));
    if (q.g.w > 0) {        // lens flare: the bright parts mirrored through the middle, and a ring
        const float sc[4] = { 1.0, 0.55, -0.4, 1.6 };
        const float3 tint[4] = { float3(1, 0.8, 0.55), float3(0.6, 0.85, 1), float3(0.85, 1, 0.7), float3(1, 0.65, 0.9) };
        float3 fl = 0;
        for (int i = 0; i < 4; i++) {
            const float2 t = 0.5 + (0.5 - uv) * sc[i];
            fl += pick(bloom, t * bs, bs) * tint[i] * (1 - smoothstep(0.0, 0.75, length(t - 0.5)));
        }
        fl += pick(bloom, (uv + normalize(0.5 - uv + 1e-5) * 0.3) * bs, bs) * float3(0.9, 0.9, 1) * 0.5;
        float broad = 0;    // a wide bright sky would mirror into a haze: less flare the more of the picture is bright
        for (int i = 0; i < 9; i++) broad += dot(pick(bloom, float2(0.17 + 0.33 * float(i % 3), 0.17 + 0.33 * float(i / 3)) * bs, bs), grey);
        fl /= 1 + 16 * broad * q.g.w;
        c = 1 - (1 - c) * (1 - min(fl * q.g.w, 1.0));
    }
    if (q.b.z != 0) {       // vibrance: lifts dull colours more than strong ones
        const float sat = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
        const float l = dot(c, grey);
        c = clamp(l + (c - l) * (1 + q.b.z * (1 - sat)), 0.0, 1.0);      // not mix(): a factor above 1 is undefined there
    }
    if (q.f.w > 0) c = mix(c, c * c * (3 - 2 * c), q.f.w * smoothstep(0.25, 0.6, c));
    c *= q.f.rgb;
    if (q.e.z != 0) { const float l = dot(c, grey); c = l + (c - l) * (1 + q.e.z); }
    if (q.e.y != 0) c = clamp(c + q.e.y * (c - 0.5) * 4 * c * (1 - c), 0.0, 1.0);
    if (q.e.x > 0) c = clamp(c + q.e.x * 0.5 * (1 - c * 0.5) * smoothstep(0.0, 0.12, c), 0.0, 1.0);     // black stays black
    else if (q.e.x < 0) c *= 1 + q.e.x * 0.75;
    if (q.e.w != 1 && q.e.w > 0) c = pow(max(c, 0.0), 1 / q.e.w);
    if (q.c.x > 0.5) {
        c *= mix(0.5, 1.12, pow(max(sin(3.14159265 * fract(uv.y * q.c.y)), 0.0), 0.7));
        if (q.c.x > 1.5) {
            const int k = int(in.position.x) % 3;
            c *= (k == 0 ? float3(1, 0.7, 0.7) : k == 1 ? float3(0.7, 1, 0.7) : float3(0.7, 0.7, 1)) * 1.25;
        }
    }
    if (q.c.z > 0) c *= 1 - q.c.z * dot(uv - 0.5, uv - 0.5) * 1.6;
    if (q.g.y > 0) {
        const float n = hash(floor(in.position.xy) + float2(q.c.w * 17, q.c.w * 31)) - 0.5;
        c += n * q.g.y * (1 - abs(2 * dot(c, grey) - 1) * 0.7);
    }
    return float4(clamp(c, 0.0, 1.0), 1);
}

vertex float4 box_vertex(uint n [[vertex_id]], uint i [[instance_id]], constant int4 *boxes [[buffer(0)]], constant float2 &window [[buffer(1)]])
{
    const float2 at = float2(boxes[i].xy) + float2(boxes[i].zw) * float2(n & 1, n >> 1);
    return float4(at.x / window.x * 2 - 1, 1 - at.y / window.y * 2, 0, 1);
}
fragment float4 box_fragment(constant float4 &colour [[buffer(0)]]) { return colour; }
)MSL";
