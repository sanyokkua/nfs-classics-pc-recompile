#version 450
// SPDX-License-Identifier: GPL-3.0-or-later
// The Glide pixel pipeline on the GPU, the same arithmetic as glide_raster.c (the CPU path): texture (mipmap level per
// pixel from the screen-space derivatives, point or bilinear with 8-bit weights, wrap or clamp), texture combine,
// chroma key, colour/alpha combine, alpha test, fog (table by w or iterated alpha). Depth is written as a value that
// falls as Glide's grows (1 / (1 + w) for the w-buffer, 1 - z / 65536 for the z-buffer), so the pipeline's compare is
// Glide's mirrored. Blending and the colour masks are the pipeline's.
// Port options (push constants; all off = the Voodoo's arithmetic): anisotropic filtering (up to N bilinear taps along
// the footprint's long axis, the mipmap level from the long axis / N), smooth cut-out edges (a chroma-keyed texture's
// key is tested per texel and weighted by the bilinear weights: the edge follows the filtered outline, and no key colour
// bleeds into the edge; a 1-bit-alpha texture under the alpha test is cut where its filtered alpha crosses one half),
// and with MSAA that coverage becomes the sample mask. tex.x is 2 for a 1-bit-alpha (ARGB1555) texture.
layout(location = 0) noperspective in vec4 v_col;
layout(location = 1) noperspective in vec4 v_zwst;
layout(location = 0) out vec4 o;
layout(push_constant) uniform PC { vec2 inv_size; int state; int mode; int aniso; int flags; } pc;
// flags: bit 0 smooth cut-out edges, bits 4-7 MSAA samples (0 or 1: none)

struct St {
    ivec4 cc;       // colour combine: function, factor, local, other
    ivec4 ac;       // alpha combine: function, factor, local, other
    ivec4 tc;       // texture combine: function, factor, alpha function, alpha factor
    ivec4 inv;      // invert: colour, alpha, texture colour, texture alpha
    ivec4 at;       // alpha test function, reference, chroma key on, chroma key RGB
    ivec4 fog;      // fog mode, fog table (-1 none), depth mode, depth bias
    ivec4 tex;      // texture used, min filter, mag filter, mipmapping
    ivec4 tex2;     // clamp s, clamp t, levels, depth test
    vec4 konst;     // constant colour
    vec4 fogc;      // fog colour, texels per Glide s/t unit
};
layout(std430, set = 0, binding = 0) readonly buffer States { St st[]; };
layout(std430, set = 0, binding = 1) readonly buffer Fog { float fogt[]; };
layout(set = 1, binding = 0) uniform sampler2D tex;

float factor(int fac, float local, float other_a, float local_a, float tex_a) {
    switch (fac) {
    case 0: return 0.0;
    case 1: return local;
    case 2: return other_a;
    case 3: return local_a;
    case 4: return tex_a;
    case 8: return 1.0;
    case 9: return 1.0 - local;
    case 10: return 1.0 - other_a;
    case 11: return 1.0 - local_a;
    case 12: return 1.0 - tex_a;
    case 13: return 1.0;
    }
    return 0.0;
}

float combine(int fn, float f, float local, float other, float local_a, int inv) {
    float r;
    switch (fn) {
    case 0: r = 0.0; break;
    case 1: r = local; break;
    case 2: r = local_a; break;
    case 3: r = f * other; break;
    case 4: r = f * other + local; break;
    case 5: r = f * other + local_a; break;
    case 6: r = f * (other - local); break;
    case 7: r = f * (other - local) + local; break;
    case 8: r = f * (other - local) + local_a; break;
    case 9: r = local - f * local; break;
    case 16: r = local_a - f * local; break;
    default: r = local; break;
    }
    r = clamp(r, 0.0, 1.0);
    return inv != 0 ? 1.0 - r : r;
}

bool cmpf(int fn, float a, float b) {
    switch (fn) {
    case 0: return false;
    case 1: return a < b;
    case 2: return a == b;
    case 3: return a <= b;
    case 4: return a > b;
    case 5: return a != b;
    case 6: return a >= b;
    }
    return true;
}

float fog_of(int t, float w) {
    int base = t * 64;
    if (!(w > 1.0)) return fogt[base];
    uint bits = floatBitsToUint(w);
    int e = int(bits >> 23) - 127;
    if (e > 15) return fogt[base + 63];
    float m = uintBitsToFloat((bits & 0x7fffffu) | 0x3f800000u);
    const float step[5] = float[5](1.0, 8.0 / 7.0, 8.0 / 6.0, 8.0 / 5.0, 2.0);
    int j = m < step[1] ? 0 : m < step[2] ? 1 : m < step[3] ? 2 : 3;
    int i = 4 * e + j;
    float f = (m - step[j]) / (step[j + 1] - step[j]);
    float a = fogt[base + i], b = i + 1 < 64 ? fogt[base + i + 1] : fogt[base + 63];
    return a + (b - a) * f;
}

uvec4 fetch(int l, int x, int y, ivec2 sz, bool cs, bool ct) {
    x = cs ? clamp(x, 0, sz.x - 1) : (x & (sz.x - 1));
    y = ct ? clamp(y, 0, sz.y - 1) : (y & (sz.y - 1));
    return uvec4(roundEven(texelFetch(tex, ivec2(x, y), l) * 255.0));
}

// one texel colour at level l; for the keyed path also whether it is the key (key: rgb, or -1 for none)
vec4 bilerp(int l, float u, float v, ivec2 sz, bool cs, bool ct, bool bil, int key, inout float cov) {
    if (!bil) {
        uvec4 c = fetch(l, int(floor(u)), int(floor(v)), sz, cs, ct);
        if (key >= 0) cov = (c.r | c.g << 8 | c.b << 16) == uint(key) ? 0.0 : 1.0;
        return vec4(c) / 255.0;
    }
    float x = u - 0.5, y = v - 0.5, fx0 = floor(x), fy0 = floor(y);
    int x0 = int(fx0), y0 = int(fy0);
    uint fx = uint((x - fx0) * 256.0), fy = uint((y - fy0) * 256.0);
    uvec4 c00 = fetch(l, x0, y0, sz, cs, ct), c10 = fetch(l, x0 + 1, y0, sz, cs, ct);
    uvec4 c01 = fetch(l, x0, y0 + 1, sz, cs, ct), c11 = fetch(l, x0 + 1, y0 + 1, sz, cs, ct);
    if (key < 0) {
        uvec4 a = c00 * (256u - fx) + c10 * fx, b = c01 * (256u - fx) + c11 * fx;
        return vec4((a * (256u - fy) + b * fy + 32768u) >> 16) / 255.0;
    }
    // the key per texel: only the other texels count, by their bilinear weights
    uint k = uint(key);
    uint w00 = (c00.r | c00.g << 8 | c00.b << 16) == k ? 0u : (256u - fx) * (256u - fy);
    uint w10 = (c10.r | c10.g << 8 | c10.b << 16) == k ? 0u : fx * (256u - fy);
    uint w01 = (c01.r | c01.g << 8 | c01.b << 16) == k ? 0u : (256u - fx) * fy;
    uint w11 = (c11.r | c11.g << 8 | c11.b << 16) == k ? 0u : fx * fy;
    uint wsum = w00 + w10 + w01 + w11;
    cov = float(wsum) / 65536.0;
    if (wsum == 0u) return vec4(0.0);
    vec4 c = vec4(c00) * float(w00) + vec4(c10) * float(w10) + vec4(c01) * float(w01) + vec4(c11) * float(w11);
    return c / (float(wsum) * 255.0);
}

// The texel colour at (u, v) in level-0 texels; (du, dv) per screen pixel along the footprint's long axis when the
// anisotropic option is on. cov: the share of the footprint that is not the key (keyed path only).
vec4 sample_tex(St s, float u, float v, float r2, float r2min, vec2 major, int key, out float cov) {
    cov = 1.0;
    int l = 0;
    int n = 1;
    if (pc.aniso > 1 && s.tex.w != 0 && r2 > 1.0 && r2min > 0.0) {
        n = min(int(ceil(sqrt(r2 / r2min))), pc.aniso);
        r2 = max(r2 / float(n * n), r2min);
    }
    bool bil = s.tex.z != 0;
    if (r2 > 1.0) {
        bil = s.tex.y != 0;
        if (s.tex.w != 0) {
            int e = int((floatBitsToUint(r2) >> 23) & 255u) - 127;
            l = min((e + 1) >> 1, s.tex2.z - 1);
        }
    }
    float k = 1.0 / float(1 << l);
    ivec2 sz = textureSize(tex, l);
    bool cs = s.tex2.x != 0, ct = s.tex2.y != 0;
    if (n == 1) return bilerp(l, u * k, v * k, sz, cs, ct, bil, key, cov);
    vec4 acc = vec4(0.0);
    float cacc = 0.0;
    for (int i = 0; i < n; i++) {
        float f = (float(i) + 0.5) / float(n) - 0.5;
        float c1 = 1.0;
        vec4 t = bilerp(l, (u + major.x * f) * k, (v + major.y * f) * k, sz, cs, ct, bil, key, c1);
        acc += t * (key >= 0 ? c1 : 1.0);
        cacc += c1;
    }
    cov = cacc / float(n);
    return key >= 0 ? (cacc > 0.0 ? acc / cacc : vec4(0.0)) : acc / float(n);
}

void main() {
    // every sample by default: a shader that writes the sample mask on one path must write it on all (MoltenVK leaves
    // it undefined otherwise, which dropped every fragment)
    gl_SampleMask[0] = -1;
    // the plane gradients first, in uniform control flow (the interpolants are linear: exact)
    float dsx = dFdx(v_zwst.z), dsy = dFdy(v_zwst.z), dtx = dFdx(v_zwst.w), dty = dFdy(v_zwst.w);
    float dwx = dFdx(v_zwst.y), dwy = dFdy(v_zwst.y);
    if (pc.mode == 1) {         // a linear frame buffer write: game pixels, alpha 0 not written
        vec4 c = texelFetch(tex, ivec2(floor(v_zwst.zw)), 0);
        if (c.a == 0.0) discard;
        o = c;
        gl_FragDepth = 1.0;
        return;
    }
    St s = st[pc.state];
    float oow = v_zwst.y;
    float w = oow != 0.0 ? 1.0 / oow : 1e30;
    bool wmode = s.fog.z == 2 || s.fog.z == 4;
    bool dtest = s.tex2.w != 0;
    float dv = 0.0;
    // the z-buffer value is 16 bits: the iterated 1/z is clamped to 0..65535 before and after the bias (the Voodoo's
    // pipeline); an ooz of 65536 (NFS Porsche Unleashed's menu popups) is the nearest value, not beyond it
    if (dtest) dv = wmode ? w : clamp(clamp(v_zwst.x, 0.0, 65535.0) + float(s.fog.w), 0.0, 65535.0);
    vec4 it = clamp(v_col * (1.0 / 255.0), 0.0, 1.0);
    vec4 tc = vec4(0.0);
    float r2mag = 1e9;          // level-0 texels per pixel, squared (the smooth alpha cut-out: only when magnified)
    int ms = (pc.flags >> 4) & 15;
    if (s.tex.x != 0) {
        float ts = s.fogc.w, ss = v_zwst.z * w, tt = v_zwst.w * w;
        float dudx = (dsx - ss * dwx) * w * ts, dvdx = (dtx - tt * dwx) * w * ts;
        float dudy = (dsy - ss * dwy) * w * ts, dvdy = (dty - tt * dwy) * w * ts;
        float rx = dudx * dudx + dvdx * dvdx, ry = dudy * dudy + dvdy * dvdy;
        float r2 = max(rx, ry);
        r2mag = r2;
        // smooth cut-out edges: the texture's own colour is what the key test sees (texture combine "local", not
        // inverted), so the key can be tested per texel
        bool keyed = s.at.z != 0 && (pc.flags & 1) != 0 && s.tc.x == 1 && s.inv.z == 0;
        float cov;
        vec4 t = sample_tex(s, ss * ts, tt * ts, r2, min(rx, ry), rx >= ry ? vec2(dudx, dvdx) : vec2(dudy, dvdy),
                            keyed ? s.at.w : -1, cov);
        for (int k = 0; k < 3; k++)
            tc[k] = combine(s.tc.x, factor(s.tc.y, t[k], 0.0, t.a, t.a), t[k], 0.0, t.a, s.inv.z);
        tc.a = combine(s.tc.z, factor(s.tc.w, t.a, 0.0, t.a, t.a), t.a, 0.0, t.a, s.inv.w);
        if (keyed) {
            if (ms > 1) {           // the share of the samples that the texture covers
                int m = int(cov * float(ms) + 0.5);
                if (m == 0) discard;
                gl_SampleMask[0] = (1 << m) - 1;
            } else if (cov < 0.5)
                discard;
        } else if (s.at.z != 0) {
            uvec3 k8 = uvec3(roundEven(tc.rgb * 255.0));
            if ((k8.r | k8.g << 8 | k8.b << 16) == uint(s.at.w)) discard;
        }
    }
    vec3 cl = s.cc.z == 0 ? it.rgb : s.konst.rgb;
    vec3 co = s.cc.w == 0 ? it.rgb : s.cc.w == 1 ? tc.rgb : s.konst.rgb;
    float al = s.ac.z == 0 ? it.a : s.ac.z == 1 ? s.konst.a : (dtest ? min(dv / 65535.0, 1.0) : 0.0);
    float ao = s.ac.w == 0 ? it.a : s.ac.w == 1 ? tc.a : s.konst.a;
    vec4 col;
    for (int k = 0; k < 3; k++)
        col[k] = combine(s.cc.x, factor(s.cc.y, cl[k], ao, al, tc.a), cl[k], co[k], al, s.inv.x);
    col.a = combine(s.ac.x, factor(s.ac.y, al, ao, al, tc.a), al, ao, al, s.inv.y);
    // smooth alpha cut-out: a 1-bit-alpha texture (tex.x 2) tested "greater than a low reference" draws the outline
    // where its filtered alpha crosses one half (the texture's own outline, not texel squares); with MSAA the alpha
    // gives the share of samples. Magnified textures only: minified ones keep the game's test (thin far foliage).
    bool acut = (pc.flags & 1) != 0 && s.tex.x == 2 && (s.at.x == 4 || s.at.x == 6) && s.at.y < 128 && s.ac.w == 1 &&
                r2mag <= 1.0;
    if (acut) {
        if (ms > 1) {
            float cov = clamp((col.a - 0.5) / max(sqrt(r2mag), 1.0 / 64.0) + 0.5, 0.0, 1.0);
            int m = int(cov * float(ms) + 0.5);
            if (m == 0) discard;
            gl_SampleMask[0] = (1 << m) - 1;
        } else if (col.a < 0.5)
            discard;
    } else if (s.at.x != 7 && !cmpf(s.at.x, floor(col.a * 255.0 + 0.5), float(s.at.y))) discard;
    int fm = s.fog.x & 255;
    if (fm == 1 || (fm == 2 && s.fog.y >= 0)) {
        float f = fm == 1 ? it.a : fog_of(s.fog.y, w);
        col.rgb += (s.fogc.rgb - col.rgb) * f;
    }
    o = col;
    gl_FragDepth = !dtest ? 1.0 : wmode ? 1.0 / (1.0 + max(dv, 0.0)) : clamp(1.0 - dv / 65536.0, 0.0, 1.0);
}
