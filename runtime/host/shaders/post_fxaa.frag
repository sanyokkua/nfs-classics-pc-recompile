#version 450
// Post anti-aliasing on the scaled picture, in the manner of FXAA (luma edge detection, then a blend along the edge
// found by walking it). Own code (GPL-3.0-or-later). Works with both renderers, after scaling, so it also smooths the
// stair steps that a low internal resolution leaves.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D img;     // linear sampler; one texel per output pixel
layout(push_constant) uniform PC { vec4 a; vec4 b; vec4 c; vec4 d; } pc;   // a: size, tex size; b.x: strength 0..1
float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
vec3 at(vec2 p) { return texture(img, p / pc.a.zw).rgb; }
void main() {
    vec2 p = floor(uv * pc.a.xy) + 0.5;
    vec3 cM = at(p);
    float lM = luma(cM);
    float lN = luma(at(p + vec2(0, -1))), lS = luma(at(p + vec2(0, 1)));
    float lW = luma(at(p + vec2(-1, 0))), lE = luma(at(p + vec2(1, 0)));
    float mn = min(lM, min(min(lN, lS), min(lW, lE))), mx = max(lM, max(max(lN, lS), max(lW, lE)));
    float range = mx - mn;
    if (range < max(0.0312, mx * 0.125)) { outColor = vec4(cM, 1.0); return; }

    float lNW = luma(at(p + vec2(-1, -1))), lNE = luma(at(p + vec2(1, -1)));
    float lSW = luma(at(p + vec2(-1, 1))), lSE = luma(at(p + vec2(1, 1)));
    // Sub-pixel amount: how much the middle differs from its neighbourhood (thin lines, single pixels).
    float avg = (2.0 * (lN + lS + lW + lE) + lNW + lNE + lSW + lSE) / 12.0;
    float sub = clamp(abs(avg - lM) / range, 0.0, 1.0);
    sub = smoothstep(0.0, 1.0, sub);
    sub = sub * sub * 0.75 * pc.b.x;

    // Edge direction: horizontal when the vertical gradients are larger.
    float eH = abs(lNW - 2.0 * lW + lSW) + 2.0 * abs(lN - 2.0 * lM + lS) + abs(lNE - 2.0 * lE + lSE);
    float eV = abs(lNW - 2.0 * lN + lNE) + 2.0 * abs(lW - 2.0 * lM + lE) + abs(lSW - 2.0 * lS + lSE);
    bool horz = eH >= eV;
    float l1 = horz ? lN : lW, l2 = horz ? lS : lE;
    float g1 = abs(l1 - lM), g2 = abs(l2 - lM);
    bool first = g1 >= g2;
    float grad = 0.25 * max(g1, g2);
    vec2 step = horz ? vec2(0, first ? -1 : 1) : vec2(first ? -1 : 1, 0);
    float lLocal = 0.5 * (lM + (first ? l1 : l2));
    vec2 e = p + step * 0.5;                    // on the edge between the two pixels
    vec2 along = horz ? vec2(1, 0) : vec2(0, 1);

    // Walk both ways along the edge until its luma changes (at most 12 steps each).
    const float kSteps[12] = float[](1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0, 8.0);
    vec2 pN = e - along, pP = e + along;
    float dN = luma(at(pN)) - lLocal, dP = luma(at(pP)) - lLocal;
    bool doneN = abs(dN) >= grad, doneP = abs(dP) >= grad;
    for (int i = 1; i < 12 && !(doneN && doneP); i++) {
        if (!doneN) { pN -= along * kSteps[i]; dN = luma(at(pN)) - lLocal; doneN = abs(dN) >= grad; }
        if (!doneP) { pP += along * kSteps[i]; dP = luma(at(pP)) - lLocal; doneP = abs(dP) >= grad; }
    }
    float distN = horz ? p.x - pN.x : p.y - pN.y, distP = horz ? pP.x - p.x : pP.y - p.y;
    bool nearN = distN < distP;
    float dEnd = nearN ? dN : dP;
    float edge = 0.0;
    if ((lM - lLocal < 0.0) != (dEnd < 0.0))
        edge = 0.5 - min(distN, distP) / (distN + distP);
    float off = max(edge * pc.b.x, sub);
    outColor = vec4(at(p + step * off), 1.0);
}
