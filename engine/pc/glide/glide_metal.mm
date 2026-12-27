// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// Glide frames drawn on the GPU, through the scene hook of picture.h. glide.c records each frame into a display list; this draws the list into a
// framebuffer kept between frames (RGBA8 and 32-bit depth, the Glide framebuffer at the chosen size), then a last pass applies the game's gamma.
// The pixel arithmetic is glide_raster.c's; triangles are culled on the CPU as there.
//
// Textures: a decoded GTex gets a GPU copy the first time a frame uses it and loses it with the GTex. A linear frame buffer write becomes a texture
// and a quad. grLfbLock reads the framebuffer back. One refresh is on the GPU at a time (the window waits for it), so the buffers are used again.
// Every pipeline a Voodoo's blending can ask for is made in glide_gpu_start; one that is missing is made on the spot and reported ("not made ahead").
//
// The overlay's rows (glide_opt_*): anisotropic filtering and smooth cut-out edges are the fragment function's; MSAA draws into a multisampled pair
// kept between frames, resolved at the end of each frame. Another sample count makes the framebuffer again (one black frame).
// PC_GLIDE_STATS=1: every 2 s the frames drawn, the recording time and the chip's, triangles, draw calls and the screens they cover.
#import <Metal/Metal.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../host/host.h"
#include "../host/picture.h"
#include "../pc.h"
#include "glide_metal_test.h"

namespace
{
const char SHADERS[] = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Vertex { packed_float2 at; packed_float4 colour, zwst; };        // framebuffer pixels; 0..255; 1/z (0..65535), 1/w, s/w, t/w
struct Draw { float2 inv; int state, mode, aniso, flags; float depth, pad; float4 colour; };
// mode: 0 a triangle, 1 a linear frame buffer write, 2 a clear. flags: bit 0 smooth cut-out edges, bits 4-7 MSAA samples (0: none)
struct State {
    int4 cc;        // colour combine: function, factor, local, other
    int4 ac;        // alpha combine: function, factor, local, other
    int4 tc;        // texture combine: function, factor, alpha function, alpha factor
    int4 inv;       // invert: colour, alpha, texture colour, texture alpha
    int4 at;        // alpha test function, reference, chroma key on, chroma key RGB
    int4 fog;       // fog mode, fog table (-1 none), depth mode, depth bias
    int4 tex;       // texture used (2: 1-bit alpha), min filter, mag filter, mipmapping
    int4 tex2;      // clamp s, clamp t, levels, depth test
    float4 konst;   // constant colour
    float4 fogc;    // fog colour, texels per Glide s/t unit
};
// The setting (combine to depth mode) known when the pipeline is made, packed by setting_of(); 0: read from the state for each pixel
constant uint2 SETTING [[function_constant(0)]];
int bits(int at, int n) { return int((at < 32 ? SETTING.x >> uint(at) : SETTING.y >> uint(at - 32)) & ((1u << uint(n)) - 1)); }
State known(State s)
{
    s.cc = int4(bits(0, 5), bits(5, 4), bits(9, 1), bits(10, 2));
    s.ac = int4(bits(12, 5), bits(17, 4), bits(21, 2), bits(23, 2));
    s.inv = int4(bits(25, 1), bits(26, 1), bits(27, 1), bits(28, 1));
    s.at.x = bits(29, 3);
    s.tc = int4(bits(32, 5), bits(37, 4), bits(41, 5), bits(46, 4));
    s.at.z = bits(50, 1);
    s.fog.x = bits(51, 2);
    s.fog.z = bits(53, 2);
    s.tex = int4(bits(55, 2), bits(57, 1), bits(58, 1), bits(59, 1));
    s.tex2 = int4(bits(60, 1), bits(61, 1), s.tex2.z, s.fog.z != 0);
    return s;
}
// w = 1, so every value runs linearly over the screen, as the Voodoo iterates them; the fragment function divides s/w and t/w by 1/w
struct Point { float4 position [[position]]; float4 colour [[center_no_perspective]]; float4 zwst [[center_no_perspective]]; };
struct Out { float4 colour [[color(0)]]; float depth [[depth(any)]]; uint mask [[sample_mask]]; };

vertex Point tri_vertex(uint n [[vertex_id]], const device Vertex *v [[buffer(0)]], constant Draw &d [[buffer(1)]])
{
    const float2 at = float2(v[n].at) * d.inv * 2 - 1;
    return { float4(at.x, -at.y, 0.5, 1), float4(v[n].colour), float4(v[n].zwst) };
}

float factor(int f, float local, float other_a, float local_a, float tex_a)
{
    switch (f) {
    case 1: return local;
    case 2: return other_a;
    case 3: return local_a;
    case 4: return tex_a;
    case 8: return 1;
    case 9: return 1 - local;
    case 10: return 1 - other_a;
    case 11: return 1 - local_a;
    case 12: return 1 - tex_a;
    case 13: return 1;
    }
    return 0;
}

float combine(int fn, float f, float local, float other, float local_a, int inv)
{
    float r;
    switch (fn) {
    case 0: r = 0; break;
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
    r = clamp(r, 0.0f, 1.0f);
    return inv != 0 ? 1 - r : r;
}

bool passes(int fn, float a, float b)
{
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

float fog_of(const device float *table, float w)
{
    if (!(w > 1)) return table[0];
    const uint bits = as_type<uint>(w);
    const int e = int(bits >> 23) - 127;
    if (e > 15) return table[63];
    const float m = as_type<float>((bits & 0x7fffffu) | 0x3f800000u);
    const float step[5] = { 1.0f, 8.0f / 7, 8.0f / 6, 8.0f / 5, 2.0f };
    const int j = m < step[1] ? 0 : m < step[2] ? 1 : m < step[3] ? 2 : 3, i = 4 * e + j;
    const float f = (m - step[j]) / (step[j + 1] - step[j]), a = table[i], b = table[min(i + 1, 63)];
    return a + (b - a) * f;
}

struct Sampler { texture2d<float> tex; bool cs, ct, bilinear; int key; };       // key: the chroma key tested per texel, -1: not

uint4 texel(thread const Sampler &s, int l, int x, int y, int2 size)
{
    x = s.cs ? clamp(x, 0, size.x - 1) : (x & (size.x - 1));
    y = s.ct ? clamp(y, 0, size.y - 1) : (y & (size.y - 1));
    return uint4(rint(s.tex.read(uint2(x, y), uint(l)) * 255));
}
uint rgb_of(uint4 c) { return c.r | c.g << 8 | c.b << 16; }

// one colour at level l; cov: the share of it that is not the key
float4 taken(thread const Sampler &s, int l, float u, float v, int2 size, thread float &cov)
{
    cov = 1;
    if (!s.bilinear) {
        const uint4 c = texel(s, l, int(floor(u)), int(floor(v)), size);
        if (s.key >= 0) cov = rgb_of(c) == uint(s.key) ? 0 : 1;
        return float4(c) / 255;
    }
    const float x = u - 0.5f, y = v - 0.5f, fx0 = floor(x), fy0 = floor(y);
    const int x0 = int(fx0), y0 = int(fy0);
    const uint fx = uint((x - fx0) * 256), fy = uint((y - fy0) * 256);
    const uint4 c00 = texel(s, l, x0, y0, size), c10 = texel(s, l, x0 + 1, y0, size);
    const uint4 c01 = texel(s, l, x0, y0 + 1, size), c11 = texel(s, l, x0 + 1, y0 + 1, size);
    if (s.key < 0) {
        const uint4 a = c00 * (256 - fx) + c10 * fx, b = c01 * (256 - fx) + c11 * fx;
        return float4((a * (256 - fy) + b * fy + 32768) >> 16) / 255;
    }
    const uint k = uint(s.key);         // only the other texels count, by their weights
    const uint w00 = rgb_of(c00) == k ? 0 : (256 - fx) * (256 - fy), w10 = rgb_of(c10) == k ? 0 : fx * (256 - fy);
    const uint w01 = rgb_of(c01) == k ? 0 : (256 - fx) * fy, w11 = rgb_of(c11) == k ? 0 : fx * fy;
    const uint sum = w00 + w10 + w01 + w11;
    cov = float(sum) / 65536;
    if (sum == 0) return 0;
    return (float4(c00) * float(w00) + float4(c10) * float(w10) + float4(c01) * float(w01) + float4(c11) * float(w11)) / (float(sum) * 255);
}

// The colour at (u, v) in level-0 texels. r2: squared texels per pixel along the longer axis (major), r2min along the shorter.
float4 sampled(thread Sampler &s, thread const State &st, int aniso, float u, float v, float r2, float r2min, float2 major, thread float &cov)
{
    int l = 0, n = 1;
    if (aniso > 1 && st.tex.w != 0 && r2 > 1 && r2min > 0) {
        n = min(int(ceil(sqrt(r2 / r2min))), aniso);
        r2 = max(r2 / float(n * n), r2min);
    }
    s.bilinear = st.tex.z != 0;
    if (r2 > 1) {
        s.bilinear = st.tex.y != 0;
        if (st.tex.w != 0) l = min((int((as_type<uint>(r2) >> 23) & 255) - 127 + 1) >> 1, st.tex2.z - 1);
    }
    const float k = 1.0f / float(1 << l);
    const int2 size = int2(s.tex.get_width(uint(l)), s.tex.get_height(uint(l)));
    if (n == 1) return taken(s, l, u * k, v * k, size, cov);
    float4 sum = 0;
    float share = 0;
    for (int i = 0; i < n; i++) {
        const float f = (float(i) + 0.5f) / float(n) - 0.5f;
        float c;
        const float4 t = taken(s, l, (u + major.x * f) * k, (v + major.y * f) * k, size, c);
        sum += t * c;
        share += c;
    }
    cov = share / float(n);
    return share > 0 ? sum / share : 0;
}

fragment Out tri_fragment(Point p [[stage_in]], constant Draw &d [[buffer(0)]], constant State *states [[buffer(1)]], const device float *fogs [[buffer(2)]],
                          texture2d<float> tex [[texture(0)]])
{
    // the gradients first, before any branch
    const float4 dx = dfdx(p.zwst), dy = dfdy(p.zwst);
    Out o = { d.colour, d.depth, 0xffffffffu };
    if (SETTING.y == 0 && d.mode == 2) return o;
    if (SETTING.y == 0 && d.mode == 1) {                  // game pixels, alpha 0 not written
        o.colour = tex.read(uint2(floor(p.zwst.zw)));
        if (o.colour.a == 0) discard_fragment();
        return o;
    }
    State s = states[d.state];
    if (SETTING.y != 0) s = known(s);
    const float oow = p.zwst.y, w = oow != 0 ? 1 / oow : 1e30f;
    const bool by_w = s.fog.z == 2 || s.fog.z == 4, tested = s.tex2.w != 0;
    // the z-buffer value is 16 bits: clamped before and after the bias, as in the Voodoo's pipeline
    const float dv = !tested ? 0 : by_w ? w : clamp(clamp(p.zwst.x, 0.0f, 65535.0f) + float(s.fog.w), 0.0f, 65535.0f);
    const float4 it = clamp(p.colour * (1.0f / 255), 0.0f, 1.0f);
    float4 tc = 0;
    float r2mag = 1e9f;                 // texels per pixel, squared (smooth alpha cut-out: only when magnified)
    const int samples = (d.flags >> 4) & 15;
    if (s.tex.x != 0) {
        const float ts = s.fogc.w, ss = p.zwst.z * w, tt = p.zwst.w * w;
        const float2 along_x = float2((dx.z - ss * dx.y) * w * ts, (dx.w - tt * dx.y) * w * ts);
        const float2 along_y = float2((dy.z - ss * dy.y) * w * ts, (dy.w - tt * dy.y) * w * ts);
        const float rx = along_x.x * along_x.x + along_x.y * along_x.y, ry = along_y.x * along_y.x + along_y.y * along_y.y;
        r2mag = max(rx, ry);
        // smooth cut-out edges: the key is tested per texel where the texture's own colour is what the key test sees
        const bool keyed = s.at.z != 0 && (d.flags & 1) != 0 && s.tc.x == 1 && s.inv.z == 0;
        Sampler from = { tex, s.tex2.x != 0, s.tex2.y != 0, false, keyed ? s.at.w : -1 };
        float cov;
        const float4 t = sampled(from, s, d.aniso, ss * ts, tt * ts, r2mag, min(rx, ry), rx >= ry ? along_x : along_y, cov);
        for (int k = 0; k < 3; k++) tc[k] = combine(s.tc.x, factor(s.tc.y, t[k], 0, t.a, t.a), t[k], 0, t.a, s.inv.z);
        tc.a = combine(s.tc.z, factor(s.tc.w, t.a, 0, t.a, t.a), t.a, 0, t.a, s.inv.w);
        if (keyed) {
            if (samples > 1) {          // as many samples as the texture covers
                const int m = int(cov * float(samples) + 0.5f);
                if (m == 0) discard_fragment();
                o.mask = (1u << m) - 1;
            } else if (cov < 0.5f) discard_fragment();
        } else if (s.at.z != 0 && rgb_of(uint4(rint(tc * 255))) == uint(s.at.w)) discard_fragment();
    }
    const float3 cl = s.cc.z == 0 ? it.rgb : s.konst.rgb, co = s.cc.w == 0 ? it.rgb : s.cc.w == 1 ? tc.rgb : s.konst.rgb;
    const float al = s.ac.z == 0 ? it.a : s.ac.z == 1 ? s.konst.a : tested ? min(dv / 65535, 1.0f) : 0;
    const float ao = s.ac.w == 0 ? it.a : s.ac.w == 1 ? tc.a : s.konst.a;
    float4 c;
    for (int k = 0; k < 3; k++) c[k] = combine(s.cc.x, factor(s.cc.y, cl[k], ao, al, tc.a), cl[k], co[k], al, s.inv.x);
    c.a = combine(s.ac.x, factor(s.ac.y, al, ao, al, tc.a), al, ao, al, s.inv.y);
    // smooth alpha cut-out: a magnified 1-bit-alpha texture tested "greater than a reference" ends where the texture's filtered alpha crosses one half.
    // The outline is the texture's own: how far the alpha is on its way from a hole's (none) to a full texel's (all), so a half transparent one keeps it.
    const bool smooth = (d.flags & 1) != 0 && s.tex.x == 2 && (s.at.x == 4 || s.at.x == 6) && s.ac.w == 1 && r2mag <= 1;
    const float none = smooth ? combine(s.ac.x, factor(s.ac.y, al, 0, al, 0), al, 0, al, s.inv.y) : 0;
    const float all = smooth ? combine(s.ac.x, factor(s.ac.y, al, 1, al, 1), al, 1, al, s.inv.y) : 0;
    const float ref = float(s.at.y);
    const bool cut = smooth && passes(s.at.x, floor(all * 255 + 0.5f), ref) && !passes(s.at.x, floor(none * 255 + 0.5f), ref);     // else the test does not cut holes
    const float inside = cut ? (c.a - none) / (all - none) : 0;
    if (cut && samples > 1) {
        const int m = int(clamp((inside - 0.5f) / max(sqrt(r2mag), 1.0f / 64) + 0.5f, 0.0f, 1.0f) * float(samples) + 0.5f);
        if (m == 0) discard_fragment();
        o.mask = (1u << m) - 1;
    } else if (cut) {
        if (inside < 0.5f) discard_fragment();
    } else if (s.at.x != 7 && !passes(s.at.x, floor(c.a * 255 + 0.5f), ref)) discard_fragment();
    const int fog = s.fog.x & 255;
    if (fog == 1 || (fog == 2 && s.fog.y >= 0)) c.rgb += (s.fogc.rgb - c.rgb) * (fog == 1 ? it.a : fog_of(fogs + s.fog.y * 64, w));
    o.colour = c;
    // a value that falls as Glide's grows: the compare is Glide's, mirrored
    o.depth = !tested ? 1 : by_w ? 1 / (1 + max(dv, 0.0f)) : clamp(1 - dv / 65536, 0.0f, 1.0f);
    return o;
}

vertex float4 shown_vertex(uint n [[vertex_id]]) { return float4(float((n << 1) & 2) * 2 - 1, 1 - float(n & 2) * 2, 0, 1); }
fragment float4 shown_fragment(float4 position [[position]], texture2d<float> from [[texture(0)]], constant float &inv_gamma [[buffer(0)]])
{
    return float4(pow(from.read(uint2(position.xy)).rgb, float3(inv_gamma)), 1);
}
)MSL";

struct Vertex { float x, y, r, g, b, a, ooz, oow, sow, tow; };
struct State { int32_t v[8][4]; float konst[4], fogc[4]; };
struct Draw { float inv[2]; int32_t state, mode, aniso, flags; float depth, pad, colour[4]; };
static_assert(sizeof(State) == 160 && sizeof(Draw) == 48);

int state;                              // 0 not asked, 1 up, -1 not available
id<MTLDevice> device;
id<MTLFunction> f_vertex, f_fragment;           // f_fragment: the general one
id<MTLRenderPipelineState> p_shown;
std::unordered_map<uint32_t, id<MTLRenderPipelineState>> pipes;
std::map<std::pair<uint64_t, uint32_t>, id<MTLRenderPipelineState>> special;    // of glide_settings
bool general_only;
unsigned general_draws;
id<MTLDepthStencilState> depths[8][2], no_depth;
id<MTLTexture> colour, depth, ms_colour, ms_depth, shown, white;
id<MTLBuffer> b_vertices, b_states, b_fog;
int width, height, samples = 1;
bool have_picture;
unsigned late_pipelines;

// ---- pipelines: one for each blending, colour mask and sample count
// key: blend on | src << 1 | dst << 5 | alpha src << 9 | alpha dst << 13 | rgb mask << 17 | alpha mask << 18 | samples << 24
enum : uint32_t { RGB = 1u << 17, ALPHA = 1u << 18 };

uint32_t key_of(int bs, int bd, int as, int ad, bool rgb, bool alpha)
{
    if (!rgb) bs = 4, bd = 0;           // what is not written has no blending: fewer pipelines
    if (!alpha) as = 4, ad = 0;
    const uint32_t masks = (rgb ? RGB : 0) | (alpha ? ALPHA : 0);
    if (bs == 4 && bd == 0 && as == 4 && ad == 0) return masks;
    return masks | 1u | (uint32_t)(bs & 15) << 1 | (uint32_t)(bd & 15) << 5 | (uint32_t)(as & 15) << 9 | (uint32_t)(ad & 15) << 13;
}
uint32_t key_of(const GState &s)
{
    if (s.bl_s == 4 && s.bl_d == 0) return key_of(4, 0, 4, 0, s.rgb_mask, s.a_mask);        // no blending at all, as glide_raster.c
    return key_of(s.bl_s, s.bl_d, s.bl_as, s.bl_ad, s.rgb_mask, s.a_mask);
}

MTLBlendFactor blend_factor(uint32_t f, bool src)
{
    switch (f & 15) {
    case 0: return MTLBlendFactorZero;
    case 1: return MTLBlendFactorSourceAlpha;
    case 2: return src ? MTLBlendFactorDestinationColor : MTLBlendFactorSourceColor;
    case 3: return MTLBlendFactorDestinationAlpha;
    case 5: return MTLBlendFactorOneMinusSourceAlpha;
    case 6: return src ? MTLBlendFactorOneMinusDestinationColor : MTLBlendFactorOneMinusSourceColor;
    case 7: return MTLBlendFactorOneMinusDestinationAlpha;
    case 15: return src ? MTLBlendFactorSourceAlphaSaturated : MTLBlendFactorOne;
    }
    return MTLBlendFactorOne;
}

id<MTLRenderPipelineState> make_pipe(uint32_t key, id<MTLFunction> fragment, NSError **problem)
{
    MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
    d.vertexFunction = f_vertex;
    d.fragmentFunction = fragment;
    d.rasterSampleCount = key >> 24;
    d.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    MTLRenderPipelineColorAttachmentDescriptor *c = d.colorAttachments[0];
    c.pixelFormat = MTLPixelFormatRGBA8Unorm;
    c.writeMask = (key & RGB ? MTLColorWriteMaskRed | MTLColorWriteMaskGreen | MTLColorWriteMaskBlue : 0) | (key & ALPHA ? MTLColorWriteMaskAlpha : 0);
    if (key & 1) {
        c.blendingEnabled = YES;
        c.sourceRGBBlendFactor = blend_factor(key >> 1, true);
        c.destinationRGBBlendFactor = blend_factor(key >> 5, false);
        c.sourceAlphaBlendFactor = blend_factor(key >> 9, true);
        c.destinationAlphaBlendFactor = blend_factor(key >> 13, false);
    }
    return [device newRenderPipelineStateWithDescriptor:d error:problem];
}

id<MTLRenderPipelineState> pipe(uint32_t key)
{
    key |= (uint32_t)samples << 24;
    const auto it = pipes.find(key);
    if (it != pipes.end()) return it->second;
    late_pipelines++;
    fprintf(stderr, "[glide] pipeline %x was not made ahead\n", key);
    return pipes[key] = make_pipe(key, f_fragment, nil);
}

// The part of a setting the fragment function branches on, for its known(); bit 63 marks it. What cannot matter is 0, so that one entry stands for all.
uint64_t setting_of(const State &s)
{
    uint64_t k = 0;
    int at = 0;
    const auto put = [&](int v, int n) { k |= (uint64_t)v << at, at += n; };
    const auto fn = [&](int v) { put(std::min(v, 31), 5); };
    const auto fac = [&](int v) { put(v > 13 ? 0 : v, 4); };            // unknown: 0
    const bool tex = s.v[6][0] != 0;
    fn(s.v[0][0]), fac(s.v[0][1]), put(s.v[0][2] != 0, 1), put(std::min(s.v[0][3], 2), 2);
    fn(s.v[1][0]), fac(s.v[1][1]), put(std::min(s.v[1][2], 2), 2), put(std::min(s.v[1][3], 2), 2);
    put(s.v[3][0] != 0, 1), put(s.v[3][1] != 0, 1), put(tex && s.v[3][2], 1), put(tex && s.v[3][3], 1);
    put(std::min(s.v[4][0], 7), 3);
    fn(tex ? s.v[2][0] : 0), fac(tex ? s.v[2][1] : 0), fn(tex ? s.v[2][2] : 0), fac(tex ? s.v[2][3] : 0);
    put(tex && s.v[4][2], 1);
    const int fog = s.v[5][0] & 255, depth = s.v[5][2];
    put(fog == 1 || fog == 2 ? fog : 0, 2), put(depth == 2 || depth == 4 ? 2 : depth != 0, 2);
    put(s.v[6][0], 2), put(tex && s.v[6][1], 1), put(tex && s.v[6][2], 1), put(tex && s.v[6][3], 1);
    put(tex && s.v[7][0], 1), put(tex && s.v[7][1], 1);
    return k | 1ull << 63;
}

id<MTLFunction> fragment_of(id<MTLLibrary> lib, uint64_t setting, NSError **problem)
{
    const uint32_t both[2] = { (uint32_t)setting, (uint32_t)(setting >> 32) };
    MTLFunctionConstantValues *v = [MTLFunctionConstantValues new];
    [v setConstantValue:both type:MTLDataTypeUInt2 atIndex:0];
    return [lib newFunctionWithName:@"tri_fragment" constantValues:v error:problem];
}

// the pipeline of a run of triangles: its setting's own, or the general one, which is never silent
id<MTLRenderPipelineState> pipe(uint32_t key, uint64_t setting)
{
    const auto it = general_only ? special.end() : special.find({ setting, key | (uint32_t)samples << 24 });
    if (it != special.end()) return it->second;
    general_draws++;
    static std::set<std::pair<uint64_t, uint32_t>> said;
    if (!general_only && said.insert({ setting, key }).second)
        fprintf(stderr, "[glide] { 0x%016llxull, 0x%05x } is not in the game's list, or its pipeline failed: drawn with the general function\n", (unsigned long long)setting, key);
    return pipe(key);
}

bool start()
{
    NSError *problem = nil;
    MTLCompileOptions *options = [MTLCompileOptions new];
    options.mathMode = MTLMathModeSafe;         // the same arithmetic as glide_raster.c
    id<MTLLibrary> lib = [device newLibraryWithSource:@(SHADERS) options:options error:&problem];
    if (!lib) { fprintf(stderr, "[glide] Metal: %s\n", problem.localizedDescription.UTF8String); return false; }
    f_vertex = [lib newFunctionWithName:@"tri_vertex"];
    f_fragment = fragment_of(lib, 0, &problem);
    if (!f_fragment) { fprintf(stderr, "[glide] Metal: %s\n", problem.localizedDescription.UTF8String); return false; }
    MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
    d.vertexFunction = [lib newFunctionWithName:@"shown_vertex"];
    d.fragmentFunction = [lib newFunctionWithName:@"shown_fragment"];
    d.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
    p_shown = [device newRenderPipelineStateWithDescriptor:d error:&problem];

    // every colour blending with the alpha blending a Voodoo knows (one or zero), with and without the masks
    std::vector<uint32_t> keys;
    for (uint32_t n : { 1u, 2u, 4u }) {
        const auto add = [&](uint32_t key) { keys.push_back(key | n << 24); };
        add(key_of(4, 0, 4, 0, false, false)), add(key_of(4, 0, 4, 0, false, true));
        for (int s : { 0, 1, 2, 3, 4, 5, 6, 7, 15 })
            for (int t : { 0, 1, 2, 3, 4, 5, 6, 7 }) {
                add(key_of(s, t, 4, 0, true, false));
                add(key_of(s, t, 4, 0, true, true));
            }
        for (int s : { 0, 4 })
            for (int t : { 0, 4 }) add(key_of(1, 5, s, t, true, true)), add(key_of(1, 4, s, t, true, true)), add(key_of(4, 4, s, t, true, true));
    }
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    const uint64_t begun = host_ticks_ns();
    std::vector<id<MTLRenderPipelineState>> made(keys.size());
    id<MTLRenderPipelineState> __strong *out = made.data();
    const uint32_t *in = keys.data();
    dispatch_apply(keys.size(), DISPATCH_APPLY_AUTO, ^(size_t i) { @autoreleasepool { out[i] = make_pipe(in[i], f_fragment, nil); } });
    bool all = p_shown != nil;
    for (size_t i = 0; i < keys.size(); i++) all = all && (pipes[keys[i]] = made[i]) != nil;
    const uint64_t general = host_ticks_ns();
    const size_t count = (size_t)glide_settings_count;
    std::vector<id<MTLRenderPipelineState>> own(count * 3);
    id<MTLRenderPipelineState> __strong *to = own.data();
    dispatch_apply(count, DISPATCH_APPLY_AUTO, ^(size_t i) { @autoreleasepool {
        const GlideSetting &s = glide_settings[i];
        NSError *why = nil;
        id<MTLFunction> f = fragment_of(lib, s.setting, &why);
        for (uint32_t n = 0; n < 3; n++) {
            if (f) to[i * 3 + n] = make_pipe(s.blend | 1u << (24 + n), f, &why);
            if (!to[i * 3 + n]) fprintf(stderr, "[glide] { 0x%016llxull, 0x%05x } at MSAA %ux: %s\n", (unsigned long long)s.setting, s.blend, 1u << n, why.localizedDescription.UTF8String);
        }
    } });
    for (size_t i = 0; i < own.size(); i++)     // one that failed is left to the general function
        if (own[i]) special[{ glide_settings[i / 3].setting, glide_settings[i / 3].blend | 1u << (24 + i % 3) }] = own[i];
    fprintf(stderr, "[glide] %zu pipelines made in %.0f ms, %zu of %zu for the game's own settings in %.0f ms\n", keys.size(), (double)(general - begun) / 1e6,
            special.size(), own.size(), (double)(host_ticks_ns() - general) / 1e6);

    static const MTLCompareFunction ops[8] = { MTLCompareFunctionNever, MTLCompareFunctionGreater, MTLCompareFunctionEqual, MTLCompareFunctionGreaterEqual,
                                               MTLCompareFunctionLess, MTLCompareFunctionNotEqual, MTLCompareFunctionLessEqual, MTLCompareFunctionAlways };
    MTLDepthStencilDescriptor *ds = [MTLDepthStencilDescriptor new];
    no_depth = [device newDepthStencilStateWithDescriptor:ds];
    for (int f = 0; f < 8; f++)
        for (int w = 0; w < 2; w++) {
            ds.depthCompareFunction = ops[f];
            ds.depthWriteEnabled = w != 0;
            depths[f][w] = [device newDepthStencilStateWithDescriptor:ds];
        }
    return all;
}

// ---- the framebuffer
id<MTLTexture> target(int w, int h, MTLPixelFormat format, int n)
{
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget | (n == 1 ? MTLTextureUsageShaderRead : 0);
    d.storageMode = MTLStorageModePrivate;
    if (n > 1) d.textureType = MTLTextureType2DMultisample, d.sampleCount = (NSUInteger)n;
    return [device newTextureWithDescriptor:d];
}

// true when it is a new one: it starts black, its depth "w = 0"
bool framebuffer(int w, int h)
{
    const int want = glide_opt_msaa >= 4 ? 4 : glide_opt_msaa >= 2 ? 2 : 1;
    if (colour && width == w && height == h && samples == want) return false;
    if (want != samples) fprintf(stderr, "[glide] MSAA %dx\n", want);
    samples = want, width = w, height = h;
    colour = target(w, h, MTLPixelFormatRGBA8Unorm, 1);
    shown = target(w, h, MTLPixelFormatRGBA8Unorm, 1);
    depth = target(w, h, MTLPixelFormatDepth32Float, 1);
    ms_colour = samples > 1 ? target(w, h, MTLPixelFormatRGBA8Unorm, samples) : nil;
    ms_depth = samples > 1 ? target(w, h, MTLPixelFormatDepth32Float, samples) : nil;
    have_picture = false;
    fprintf(stderr, "[glide] GPU framebuffer %d x %d\n", w, h);
    return true;
}

id<MTLTexture> texture(int levels, const int *w, const int *h, const uint32_t *const *px)
{
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:(NSUInteger)w[0] height:(NSUInteger)h[0] mipmapped:NO];
    d.mipmapLevelCount = (NSUInteger)levels;
    d.storageMode = MTLStorageModeShared;
    id<MTLTexture> t = [device newTextureWithDescriptor:d];
    for (int k = 0; k < levels; k++)
        [t replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)w[k], (NSUInteger)h[k]) mipmapLevel:(NSUInteger)k withBytes:px[k] bytesPerRow:(NSUInteger)w[k] * 4];
    return t;
}

void *room(id<MTLBuffer> __strong &b, size_t n)
{
    if (!b || b.length < n) b = [device newBufferWithLength:n + n / 2 + 65536 options:MTLResourceStorageModeShared];
    return b.contents;
}

State state_of(const GState &s, const GFrame *f)
{
    const GTex *t = s.tex;
    const bool used = t && t->gpu && (s.cc_oth == 1 || s.ac_oth == 1 || s.cc_fac == 4 || s.cc_fac == 12 || s.ac_fac == 4 || s.ac_fac == 12);
    const float *tables = &f->fog[0][0];
    const int fog = s.fog_table >= tables && s.fog_table < tables + 256 * 64 ? (int)((s.fog_table - tables) / 64) : -1;
    return { { { s.cc_fn, s.cc_fac, s.cc_loc, s.cc_oth }, { s.ac_fn, s.ac_fac, s.ac_loc, s.ac_oth }, { s.tc_fn, s.tc_fac, s.tc_afn, s.tc_afac },
               { s.cc_inv, s.ac_inv, s.tc_inv, s.tc_ainv }, { s.at_fn, s.at_ref, s.chroma, (int32_t)s.chroma_rgb }, { s.fog_mode, fog, s.depth_mode, s.depth_bias },
               { used ? t->fmt == 11 ? 2 : 1 : 0, s.filt_min, s.filt_mag, s.mip_mode }, { s.clamp_s, s.clamp_t, t ? t->nlev : 1, s.depth_mode != 0 } },
             { s.konst[0], s.konst[1], s.konst[2], s.konst[3] }, { s.fog_rgb[0], s.fog_rgb[1], s.fog_rgb[2], t ? t->scale : 1 } };
}

float clear_depth(const GOp &o, const GState &s)
{
    if (s.depth_mode == 2 || s.depth_mode == 4) return 1 / (1 + std::fmax(o.depth, 0.0f));
    return std::fmin(std::fmax(1 - o.depth / 65536, 0.0f), 1.0f);
}

struct { uint64_t since; unsigned frames, tris, draws, textures, general; double ms, solid, blended; } count;    // solid, blended: screens covered
std::atomic<uint64_t> gpu_ns, gpu_longest;

bool counting()
{
    static const bool on = pc_env("GLIDE_STATS") != nullptr;
    return on;
}

// PC_GLIDE_STATS: how many pixels of the clip rectangle a triangle covers, seen or not
double covered(const GVtx *v, const MTLScissorRect &r)
{
    double x[2][9], y[2][9];
    int n = 3, a = 0;
    for (int i = 0; i < 3; i++) x[0][i] = v[i].x, y[0][i] = v[i].y;
    const double x0 = (double)r.x, y0 = (double)r.y, x1 = x0 + (double)r.width, y1 = y0 + (double)r.height;
    for (int side = 0; side < 4; side++, a ^= 1) {
        int m = 0;
        const auto in = [&](int i) { return side == 0 ? x[a][i] - x0 : side == 1 ? x1 - x[a][i] : side == 2 ? y[a][i] - y0 : y1 - y[a][i]; };
        for (int i = 0; i < n; i++) {
            const int j = (i + 1) % n;
            const double p = in(i), q = in(j);
            if (p >= 0) x[a ^ 1][m] = x[a][i], y[a ^ 1][m++] = y[a][i];
            if ((p >= 0) != (q >= 0)) x[a ^ 1][m] = x[a][i] + (x[a][j] - x[a][i]) * p / (p - q), y[a ^ 1][m++] = y[a][i] + (y[a][j] - y[a][i]) * p / (p - q);
        }
        n = m;
    }
    double area = 0;
    for (int i = 0; i < n; i++) area += x[a][i] * y[a][(i + 1) % n] - x[a][(i + 1) % n] * y[a][i];
    return std::fabs(area) / 2;
}

// ---- one frame
void draw(id<MTLCommandBuffer> commands, const GFrame *f)
{
    const GList &l = f->l;
    const unsigned before = general_draws;
    const bool fresh = framebuffer(f->w, f->h);
    if (!white) {
        const uint32_t one = 0xffffffffu, *px = &one;
        const int n = 1;
        white = texture(1, &n, &n, &px);
    }
    for (unsigned k = 0; k < l.nstates; k++)
        if (GTex *t = l.states[k].tex; t && !t->gpu) {
            t->gpu = (void *)CFBridgingRetain(texture(t->nlev, t->w, t->h, t->lev));
            count.textures++;
        }
    State *states = (State *)room(b_states, (l.nstates + 1) * sizeof(State));
    for (unsigned k = 0; k < l.nstates; k++) states[k] = state_of(l.states[k], f);
    memcpy(room(b_fog, sizeof f->fog), f->fog, sizeof f->fog);
    Vertex *vertices = (Vertex *)room(b_vertices, ((size_t)l.nops * 6 + 6) * sizeof(Vertex));
    NSUInteger nv = 0;

    MTLRenderPassDescriptor *d = [MTLRenderPassDescriptor renderPassDescriptor];
    d.colorAttachments[0].texture = samples > 1 ? ms_colour : colour;
    d.colorAttachments[0].resolveTexture = samples > 1 ? colour : nil;
    d.colorAttachments[0].loadAction = fresh ? MTLLoadActionClear : MTLLoadActionLoad;          // a frame may draw only a part
    d.colorAttachments[0].storeAction = samples > 1 ? MTLStoreActionStoreAndMultisampleResolve : MTLStoreActionStore;
    d.depthAttachment.texture = samples > 1 ? ms_depth : depth;
    d.depthAttachment.loadAction = d.colorAttachments[0].loadAction;
    d.depthAttachment.storeAction = MTLStoreActionStore;
    d.depthAttachment.clearDepth = 1;
    id<MTLRenderCommandEncoder> e = [commands renderCommandEncoderWithDescriptor:d];
    [e setVertexBuffer:b_vertices offset:0 atIndex:0];
    [e setFragmentBuffer:b_states offset:0 atIndex:1];
    [e setFragmentBuffer:b_fog offset:0 atIndex:2];
    Draw it = { { 1 / (float)f->w, 1 / (float)f->h }, 0, 0, std::max(1, (int)glide_opt_aniso), (glide_opt_smooth ? 1 : 0) | (samples > 1 ? samples << 4 : 0), 1, 0, {} };
    const auto clip = [&](const int *in, MTLScissorRect &r) {
        const int x0 = std::max(in[0], 0), y0 = std::max(in[1], 0), x1 = std::min(in[2], f->w), y1 = std::min(in[3], f->h);
        if (x0 >= x1 || y0 >= y1) return false;
        r = { (NSUInteger)x0, (NSUInteger)y0, (NSUInteger)(x1 - x0), (NSUInteger)(y1 - y0) };
        return true;
    };
    const auto go = [&](id<MTLRenderPipelineState> p, id<MTLDepthStencilState> ds, id<MTLTexture> t, MTLScissorRect r, NSUInteger first) {
        if (!p || nv == first) return;
        [e setRenderPipelineState:p];
        [e setDepthStencilState:ds];
        [e setFragmentTexture:t atIndex:0];
        [e setScissorRect:r];
        [e setVertexBytes:&it length:sizeof it atIndex:1];
        [e setFragmentBytes:&it length:sizeof it atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:first vertexCount:nv - first];
        count.draws++;
    };
    const auto quad = [&](float x0, float y0, float x1, float y1, float s, float t) {
        const Vertex q[4] = { { x0, y0, 0, 0, 0, 0, 0, 1, 0, 0 }, { x1, y0, 0, 0, 0, 0, 0, 1, s, 0 }, { x1, y1, 0, 0, 0, 0, 0, 1, s, t }, { x0, y1, 0, 0, 0, 0, 0, 1, 0, t } };
        for (int j : { 0, 1, 2, 0, 2, 3 }) vertices[nv++] = q[j];
    };
    for (unsigned k = 0; k < l.nops;) {
        const GOp &o = l.ops[k];
        const GState &s = l.states[o.state];
        const NSUInteger first = nv;
        MTLScissorRect r;
        if (o.kind == OP_TRI) {         // a run of triangles with one state, culled as glide_raster.c culls
            const bool seen = clip(s.clip, r);
            for (; k < l.nops && l.ops[k].kind == OP_TRI && l.ops[k].state == o.state; k++) {
                const GVtx *v = l.ops[k].v;
                const float area = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[2].x - v[0].x) * (v[1].y - v[0].y);
                if (!(std::fabs(area) > 1e-6f) || (s.cull == 1 && area < 0) || (s.cull == 2 && area > 0)) continue;
                for (int j = 0; j < 3; j++) vertices[nv++] = { v[j].x, v[j].y, v[j].r, v[j].g, v[j].b, v[j].a, v[j].ooz, v[j].oow, v[j].sow, v[j].tow };
                if (seen && counting()) (key_of(s) & 1 ? count.blended : count.solid) += covered(v, r) / ((double)f->w * f->h);
            }
            count.tris += (unsigned)(nv - first) / 3;
            if (!seen || nv == first) continue;
            it.state = (int32_t)o.state, it.mode = 0;
            go(pipe(key_of(s), setting_of(states[o.state])), s.depth_mode ? depths[s.depth_fn & 7][s.depth_mask != 0] : no_depth, s.tex && s.tex->gpu ? (__bridge id<MTLTexture>)s.tex->gpu : white, r, first);
            continue;
        }
        k++;
        if (!clip(o.bb, r)) continue;
        if (o.kind == OP_LFB) {
            quad((float)o.lx * f->sx + f->ox, (float)o.ly * f->sy, (float)(o.lx + o.lw) * f->sx + f->ox, (float)(o.ly + o.lh) * f->sy, (float)o.lw, (float)o.lh);
            const uint32_t *px = o.lfb;
            it.mode = 1;
            go(pipe(RGB | ALPHA), no_depth, texture(1, &o.lw, &o.lh, &px), r, first);
        } else if (s.rgb_mask || s.depth_mask) {
            quad(0, 0, (float)f->w, (float)f->h, 0, 0);
            for (int c = 0; c < 4; c++) it.colour[c] = (float)(o.color >> (8 * c) & 255) / 255;
            it.mode = 2, it.depth = clear_depth(o, s);
            go(pipe(s.rgb_mask ? RGB | ALPHA : 0), s.depth_mask ? depths[7][1] : no_depth, white, r, first);
            it.depth = 1;
        }
    }
    [e endEncoding];
    static uint64_t general_pictures, say_at = 1;
    if (general_draws != before) {
        count.general++;
        if (++general_pictures == say_at) fprintf(stderr, "[glide] %llu pictures with the general function in them\n", (unsigned long long)general_pictures), say_at *= 10;
    }

    if (f->readback) {                  // grLfbLock: the framebuffer to the game, which waits for it
        const size_t row = (size_t)f->w * 4, bytes = row * (size_t)f->h;
        id<MTLBuffer> copy = [device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
        id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
        [blit copyFromTexture:colour sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake((NSUInteger)f->w, (NSUInteger)f->h, 1)
                     toBuffer:copy destinationOffset:0 destinationBytesPerRow:row destinationBytesPerImage:0];
        [blit endEncoding];
        uint32_t *to = f->readback;
        [commands addCompletedHandler:^(id<MTLCommandBuffer> done) {
            if (done.status == MTLCommandBufferStatusCompleted) memcpy(to, copy.contents, bytes);
            glide_gpu_readback_done();
        }];
    }

    d = [MTLRenderPassDescriptor renderPassDescriptor];
    d.colorAttachments[0].texture = shown;
    d.colorAttachments[0].loadAction = MTLLoadActionDontCare;
    d.colorAttachments[0].storeAction = MTLStoreActionStore;
    e = [commands renderCommandEncoderWithDescriptor:d];
    const float inv_gamma = 1 / (f->gamma > 0.3f ? f->gamma : 1);
    [e setRenderPipelineState:p_shown];
    [e setFragmentTexture:colour atIndex:0];
    [e setFragmentBytes:&inv_gamma length:sizeof inv_gamma atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [e endEncoding];
    have_picture = true;
}

void stats(const GFrame *f, uint64_t begun)
{
    if (!counting()) return;
    count.frames++, count.ms += (double)(host_ticks_ns() - begun) / 1e6;
    if (!count.since) count.since = begun;
    if (begun - count.since < 2000000000ull) return;
    fprintf(stderr, "[glide] GPU: %u frames in %.1f s, %.2f ms each to record (%d x %d), %u triangles and %u draws a frame, %u textures uploaded, "
            "%.2f ms each on the chip (longest %.1f), %.1f screens solid and %.1f blended, %u pictures with the general function\n", count.frames,
            (double)(begun - count.since) / 1e9, count.ms / count.frames, f->w, f->h, count.tris / count.frames, count.draws / count.frames, count.textures,
            (double)gpu_ns.exchange(0) / 1e6 / count.frames, (double)gpu_longest.exchange(0) / 1e6, count.solid / count.frames, count.blended / count.frames, count.general);
    count = {};
    count.since = begun;
}

// PC_STEP_ADDR: how evenly the game's steps reach the screen, every 2 s
void steps(uint32_t step)
{
    static uint32_t last;
    static uint64_t last_t, since;
    static unsigned n, long_gaps, skipped, pictures;
    static double sum, sum2, longest;
    const uint64_t now = host_ticks_ns();
    pictures++;
    if (step != last) {
        if (last_t && step > last && step - last < 64) {
            const double ms = (double)(now - last_t) / 1e6;
            n++, sum += ms, sum2 += ms * ms, longest = std::max(longest, ms);
            long_gaps += ms > 40, skipped += step - last - 1;
        }
        last = step, last_t = now;
    }
    if (!since) since = now;
    if (now - since < 2000000000ull || !n) return;
    const double mean = sum / n;
    fprintf(stderr, "[steps] %u new steps on screen in %.1f s (%u pictures drawn): every %.1f ms (sd %.1f, longest %.1f), %u gaps over 40 ms, %u steps never shown\n", n,
            (double)(now - since) / 1e9, pictures, mean, std::sqrt(std::max(0.0, sum2 / n - mean * mean)), longest, long_gaps, skipped);
    since = now, n = long_gaps = skipped = pictures = 0, sum = sum2 = longest = 0;
}

bool scene(id<MTLCommandBuffer> commands, PictureScene *out)
{
    if (GFrame *f = glide_gpu_take()) {
        const uint64_t begun = host_ticks_ns();
        if (commands) {
            draw(commands, f);
            out->fresh = true;
            host_count_frame();
            stats(f, begun);
            if (counting()) [commands addCompletedHandler:^(id<MTLCommandBuffer> done) {
                const uint64_t ns = (uint64_t)(std::max(0.0, done.GPUEndTime - done.GPUStartTime) * 1e9);
                gpu_ns += ns;
                if (ns > gpu_longest) gpu_longest = ns;
            }];
            if (f->step) steps(f->step);
            if (f->probe_ns) fprintf(stderr, "[probe] the answering picture drawn for the screen %.1f ms after the key\n", (double)(host_ticks_ns() - f->probe_ns) / 1e6);
        }
        f->probe_ns = 0;
        const bool waiting = f->readback && !commands;          // not drawn: the game gets the framebuffer as it was
        glide_gpu_done(f);
        if (waiting) glide_gpu_readback_done();
    }
    out->texture = have_picture ? shown : nil;
    return have_picture;
}
}   // namespace

void glide_metal_draw(id<MTLCommandBuffer> commands, const GFrame *f) { draw(commands, f); }
id<MTLTexture> glide_metal_framebuffer() { return colour; }
unsigned glide_metal_late_pipelines() { return late_pipelines; }
GlideSetting glide_metal_setting(const GState &s, const GFrame *f) { return { setting_of(state_of(s, f)), key_of(s) }; }
void glide_metal_general(bool on) { general_only = on; }
unsigned glide_metal_general_draws() { return std::exchange(general_draws, 0u); }

extern "C" int glide_gpu_start(void)
{
    if (state) return state > 0;
    if (!picture_ready()) return 0;                 // no window
    device = picture_device();
    @autoreleasepool { state = start() ? 1 : -1; }
    if (state < 0) { fprintf(stderr, "[glide] drawing on the CPU\n"); return 0; }
    picture_set_scene(scene);
    return 1;
}

extern "C" void glide_gpu_tex_free(void *gpu) { CFBridgingRelease(gpu); }
