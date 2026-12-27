/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * Draws a Glide display list (glide_int.h) into the framebuffer: 64 x 64 tiles in parallel, each running the whole list
 * in order (so blending and depth see exactly the order the game drew). Pixel centres at +0.5, top-left fill rule.
 * Colours and depth are interpolated linearly in screen space (as the Voodoo iterates them), s/w, t/w and 1/w too, and
 * the texture coordinates are divided per pixel. The mipmap level is chosen per pixel from the screen-space
 * derivatives in framebuffer pixels, so a bigger framebuffer samples finer levels. */
#include "glide_int.h"

#include <dispatch/dispatch.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TILE 64

typedef struct {
    float e[3][3];              /* edge i: A x + B y + C (inside > 0) */
    int tl[3];                  /* top-left edge: 0 counts as inside */
    float p[8][3];              /* planes: value at origin, d/dx, d/dy (r g b a ooz oow sow tow) */
    int ok;
} Setup;

enum { PR, PG, PB, PA, PZ, PW, PS, PT };

static void setup_tri(const GOp *o, const GState *st, Setup *s) {
    const GVtx *v = o->v;
    float area = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[2].x - v[0].x) * (v[1].y - v[0].y);
    s->ok = 0;
    if (!(fabsf(area) > 1e-6f)) return;
    /* Glide's sign: GR_CULL_NEGATIVE removes triangles whose area (as computed here, y down) is negative */
    if (st->cull == 1 && area < 0) return;
    if (st->cull == 2 && area > 0) return;
    float sg = area > 0 ? 1.0f : -1.0f;
    for (int i = 0; i < 3; i++) {
        const GVtx *a = &v[i], *b = &v[(i + 1) % 3];
        float A = (a->y - b->y) * sg, B = (b->x - a->x) * sg;
        s->e[i][0] = A; s->e[i][1] = B; s->e[i][2] = -(A * a->x + B * a->y);
        s->tl[i] = A > 0 || (A == 0 && B < 0);
    }
    float x10 = v[1].x - v[0].x, y10 = v[1].y - v[0].y, x20 = v[2].x - v[0].x, y20 = v[2].y - v[0].y;
    const float *f0 = &v[0].ooz, *f1 = &v[1].ooz, *f2 = &v[2].ooz;   /* ooz oow r g b a sow tow */
    static const int map[8] = {2, 3, 4, 5, 0, 1, 6, 7};             /* plane -> field after ooz */
    for (int k = 0; k < 8; k++) {
        int m = map[k];
        float a0 = f0[m], d1 = f1[m] - a0, d2 = f2[m] - a0;
        float dx = (d1 * y20 - d2 * y10) / area, dy = (d2 * x10 - d1 * x20) / area;
        s->p[k][0] = a0 - dx * v[0].x - dy * v[0].y;
        s->p[k][1] = dx;
        s->p[k][2] = dy;
    }
    s->ok = 1;
}

/* ---- textures */
static inline uint32_t texel(const GTex *t, int l, int x, int y, int cs, int ct) {
    int w = t->w[l], h = t->h[l];
    if (cs) x = x < 0 ? 0 : x >= w ? w - 1 : x; else x &= w - 1;
    if (ct) y = y < 0 ? 0 : y >= h ? h - 1 : y; else y &= h - 1;
    return t->lev[l][y * w + x];
}

/* r2: the squared texel footprint of a pixel; the level is round(log2(r2) / 2), from the exponent bits (exact: the
 * rounding boundaries are odd powers of two) */
static inline void sample(const GState *st, float u, float v, float r2, float out[4]) {
    const GTex *t = st->tex;
    int l = 0, bil = st->filt_mag;
    if (r2 > 1) {
        bil = st->filt_min;
        if (st->mip_mode) {
            uint32_t b;
            memcpy(&b, &r2, 4);
            l = ((int)(b >> 23) - 127 + 1) >> 1;
            if (l >= t->nlev) l = t->nlev - 1;
        }
    }
    float k = 1.0f / (float)(1 << l);
    u *= k; v *= k;
    uint32_t c;
    if (!bil) {
        c = texel(t, l, (int)floorf(u), (int)floorf(v), st->clamp_s, st->clamp_t);
    } else {
        float x = u - 0.5f, y = v - 0.5f, fx0 = floorf(x), fy0 = floorf(y);
        int x0 = (int)fx0, y0 = (int)fy0;
        uint32_t fx = (uint32_t)((x - fx0) * 256.0f), fy = (uint32_t)((y - fy0) * 256.0f);
        uint32_t c00 = texel(t, l, x0, y0, st->clamp_s, st->clamp_t), c10 = texel(t, l, x0 + 1, y0, st->clamp_s, st->clamp_t);
        uint32_t c01 = texel(t, l, x0, y0 + 1, st->clamp_s, st->clamp_t), c11 = texel(t, l, x0 + 1, y0 + 1, st->clamp_s, st->clamp_t);
        c = 0;
        for (int s = 0; s < 32; s += 8) {
            uint32_t a = (c00 >> s & 255) * (256 - fx) + (c10 >> s & 255) * fx;
            uint32_t b = (c01 >> s & 255) * (256 - fx) + (c11 >> s & 255) * fx;
            c |= ((a * (256 - fy) + b * fy + 32768) >> 16) << s;
        }
    }
    out[0] = (float)(c & 255) * (1.0f / 255); out[1] = (float)(c >> 8 & 255) * (1.0f / 255);
    out[2] = (float)(c >> 16 & 255) * (1.0f / 255); out[3] = (float)(c >> 24) * (1.0f / 255);
}

/* ---- combine units (Glide 2: GrCombineFunction_t, GrCombineFactor_t) */
static inline float factor(int fac, float local, float other_a, float local_a, float tex_a) {
    switch (fac) {
    case 0: return 0;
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
    default: return 0;
    }
}
static inline float combine(int fn, float f, float local, float other, float local_a, int inv) {
    float r;
    switch (fn) {
    case 0: r = 0; break;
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
    r = r < 0 ? 0 : r > 1 ? 1 : r;
    return inv ? 1 - r : r;
}

static inline int cmp(int fn, float a, float b) {
    switch (fn) {
    case 0: return 0;
    case 1: return a < b;
    case 2: return a == b;
    case 3: return a <= b;
    case 4: return a > b;
    case 5: return a != b;
    case 6: return a >= b;
    default: return 1;
    }
}

/* the fog table entry for w (the table's w steps: 2^(3 + i/4) / (8 - i%4)), linearly between entries */
static inline float fog_of(const float *t, float w) {
    if (!(w > 1.0f)) return t[0];
    uint32_t bits;              /* w = m * 2^e, m in [1, 2): from the bits (w > 1: a normal number or infinity) */
    memcpy(&bits, &w, 4);
    int e = (int)(bits >> 23) - 127;
    if (e > 15) return t[63];
    bits = (bits & 0x7fffffu) | 0x3f800000u;
    float m;
    memcpy(&m, &bits, 4);
    static const float step[5] = {1.0f, 8.0f / 7, 8.0f / 6, 8.0f / 5, 2.0f};
    int j = m < step[1] ? 0 : m < step[2] ? 1 : m < step[3] ? 2 : 3;
    int i = 4 * e + j;
    float f = (m - step[j]) / (step[j + 1] - step[j]);
    float a = t[i], b = i + 1 < 64 ? t[i + 1] : t[63];
    return a + (b - a) * f;
}

static inline float blend_factor(int f, int is_src, const float s[4], const float d[4], int ch) {
    switch (f) {
    case 0: return 0;
    case 1: return s[3];
    case 2: return is_src ? d[ch] : s[ch];
    case 3: return d[3];
    case 4: return 1;
    case 5: return 1 - s[3];
    case 6: return is_src ? 1 - d[ch] : 1 - s[ch];
    case 7: return 1 - d[3];
    case 15: return is_src ? fminf(s[3], 1 - d[3]) : 1;
    default: return 1;
    }
}

static float u8f[256];          /* i / 255 (filled by glide_raster) */

/* ---- one triangle inside one tile */
static void draw_tri(const GOp *o, const Setup *s, const GState *st, GTarget *t, int tx0, int ty0, int tx1, int ty1) {
    int x0 = o->bb[0] > tx0 ? o->bb[0] : tx0, x1 = o->bb[2] < tx1 ? o->bb[2] : tx1;
    int y0 = o->bb[1] > ty0 ? o->bb[1] : ty0, y1 = o->bb[3] < ty1 ? o->bb[3] : ty1;
    if (x0 >= x1 || y0 >= y1) return;
    /* a local copy: the state's byte fields could alias the framebuffer stores, so the compiler would reload them at
     * every pixel */
    const GState local = *st;
    st = &local;
    const GTex *tex = st->tex;
    int use_tex = tex && (st->cc_oth == 1 || st->ac_oth == 1 || st->cc_fac == 4 || st->cc_fac == 12 ||
                          st->ac_fac == 4 || st->ac_fac == 12);
    int wmode = st->depth_mode == 2 || st->depth_mode == 4;
    int dtest = st->depth_mode != 0;
    int blend = !(st->bl_s == 4 && st->bl_d == 0);
    float tscale = tex ? tex->scale : 1;
    /* the common combine settings, done without the general functions (the same arithmetic) */
    int tc_plain = st->tc_fn == 1 && st->tc_afn == 1 && !st->tc_inv && !st->tc_ainv;     /* TMU output = texel */
    int cc_mod = st->cc_fn == 3 && st->cc_fac == 1 && st->cc_loc == 0 && st->cc_oth == 1 && !st->cc_inv;
    int cc_iter = st->cc_fn == 1 && st->cc_loc == 0 && !st->cc_inv;
    int ac_mod = st->ac_fn == 3 && st->ac_fac == 1 && st->ac_loc == 0 && st->ac_oth == 1 && !st->ac_inv;
    int ac_iter = st->ac_fn == 1 && st->ac_loc == 0 && !st->ac_inv;
    int bl_alpha = st->bl_s == 1 && st->bl_d == 5;                                      /* src a, 1 - src a */
    for (int y = y0; y < y1; y++) {
        float py = (float)y + 0.5f, px0 = (float)x0 + 0.5f;
        float e0 = s->e[0][0] * px0 + s->e[0][1] * py + s->e[0][2];
        float e1 = s->e[1][0] * px0 + s->e[1][1] * py + s->e[1][2];
        float e2 = s->e[2][0] * px0 + s->e[2][1] * py + s->e[2][2];
        uint32_t *cp = t->color + (size_t)y * t->w;
        float *dp = t->depth + (size_t)y * t->w;
        for (int x = x0; x < x1; x++, e0 += s->e[0][0], e1 += s->e[1][0], e2 += s->e[2][0]) {
            if (e0 < 0 || e1 < 0 || e2 < 0) continue;
            if ((e0 == 0 && !s->tl[0]) || (e1 == 0 && !s->tl[1]) || (e2 == 0 && !s->tl[2])) continue;
            float fx = (float)x + 0.5f;
#define AT(k) (s->p[k][0] + s->p[k][1] * fx + s->p[k][2] * py)
            float oow = AT(PW);
            float w = oow != 0 ? 1.0f / oow : 1e30f;
            float dv = 0;
            if (dtest) {
                if (wmode) dv = w;
                else {                       /* 16-bit z: clamped before and after the bias, as the Voodoo does */
                    dv = AT(PZ);
                    dv = (dv < 0 ? 0 : dv > 65535 ? 65535 : dv) + st->depth_bias;
                    dv = dv < 0 ? 0 : dv > 65535 ? 65535 : dv;
                }
                if (!cmp(st->depth_fn, dv, dp[x])) continue;
            }
            float it[4] = {AT(PR) * (1.0f / 255), AT(PG) * (1.0f / 255), AT(PB) * (1.0f / 255), AT(PA) * (1.0f / 255)};
            for (int k = 0; k < 4; k++) it[k] = it[k] < 0 ? 0 : it[k] > 1 ? 1 : it[k];
            float tc[4] = {0, 0, 0, 0};
            if (use_tex) {
                float sw = AT(PS), tw = AT(PT);
                float ss = sw * w, tt = tw * w;
                float dudx = (s->p[PS][1] - ss * s->p[PW][1]) * w * tscale, dvdx = (s->p[PT][1] - tt * s->p[PW][1]) * w * tscale;
                float dudy = (s->p[PS][2] - ss * s->p[PW][2]) * w * tscale, dvdy = (s->p[PT][2] - tt * s->p[PW][2]) * w * tscale;
                float r2 = fmaxf(dudx * dudx + dvdx * dvdx, dudy * dudy + dvdy * dvdy);
                float texel_c[4];
                sample(st, ss * tscale, tt * tscale, r2, texel_c);
                /* TMU 0: local = its texel, other = nothing upstream */
                if (tc_plain) memcpy(tc, texel_c, sizeof tc);
                else {
                for (int k = 0; k < 3; k++)
                    tc[k] = combine(st->tc_fn, factor(st->tc_fac, texel_c[k], 0, texel_c[3], texel_c[3]), texel_c[k], 0, texel_c[3], st->tc_inv);
                tc[3] = combine(st->tc_afn, factor(st->tc_afac, texel_c[3], 0, texel_c[3], texel_c[3]), texel_c[3], 0, texel_c[3], st->tc_ainv);
                }
                if (st->chroma) {
                    uint32_t k8 = (uint32_t)lrintf(tc[0] * 255) | (uint32_t)lrintf(tc[1] * 255) << 8 | (uint32_t)lrintf(tc[2] * 255) << 16;
                    if (k8 == st->chroma_rgb) continue;
                }
            }
            /* colour and alpha combine */
            const float *cl = st->cc_loc == 0 ? it : st->konst;
            const float *co = st->cc_oth == 0 ? it : st->cc_oth == 1 ? tc : st->konst;
            float al = st->ac_loc == 0 ? it[3] : st->ac_loc == 1 ? st->konst[3] : (dtest ? fminf(dv / 65535.0f, 1) : 0);
            float ao = st->ac_oth == 0 ? it[3] : st->ac_oth == 1 ? tc[3] : st->konst[3];
            float col[4];
            if (cc_mod) for (int k = 0; k < 3; k++) col[k] = it[k] * tc[k];
            else if (cc_iter) for (int k = 0; k < 3; k++) col[k] = it[k];
            else
                for (int k = 0; k < 3; k++)
                    col[k] = combine(st->cc_fn, factor(st->cc_fac, cl[k], ao, al, tc[3]), cl[k], co[k], al, st->cc_inv);
            if (ac_mod) col[3] = it[3] * tc[3];
            else if (ac_iter) col[3] = it[3];
            else col[3] = combine(st->ac_fn, factor(st->ac_fac, al, ao, al, tc[3]), al, ao, al, st->ac_inv);
            if (st->at_fn != 7 && !cmp(st->at_fn, floorf(col[3] * 255 + 0.5f), (float)st->at_ref)) continue;
            /* fog */
            int fm = st->fog_mode & 0xff;
            if (fm == 1 || (fm == 2 && st->fog_table)) {
                float f = fm == 1 ? it[3] : fog_of(st->fog_table, w);
                for (int k = 0; k < 3; k++) col[k] += (st->fog_rgb[k] - col[k]) * f;
            }
            uint32_t d0 = cp[x];
            if (blend) {
                float dst[4] = {u8f[d0 & 255], u8f[d0 >> 8 & 255], u8f[d0 >> 16 & 255], u8f[d0 >> 24]};
                float out[4];
                if (bl_alpha)
                    for (int k = 0; k < 3; k++) out[k] = col[k] * col[3] + dst[k] * (1 - col[3]);
                else
                    for (int k = 0; k < 3; k++)
                        out[k] = col[k] * blend_factor(st->bl_s, 1, col, dst, k) + dst[k] * blend_factor(st->bl_d, 0, col, dst, k);
                out[3] = col[3] * blend_factor(st->bl_as, 1, col, dst, 3) + dst[3] * blend_factor(st->bl_ad, 0, col, dst, 3);
                for (int k = 0; k < 4; k++) col[k] = out[k] > 1 ? 1 : out[k] < 0 ? 0 : out[k];
            }
            uint32_t c = (uint32_t)(col[0] * 255 + 0.5f) | (uint32_t)(col[1] * 255 + 0.5f) << 8 |
                         (uint32_t)(col[2] * 255 + 0.5f) << 16 | (uint32_t)(col[3] * 255 + 0.5f) << 24;
            if (!st->rgb_mask) c = (c & 0xff000000u) | (d0 & 0xffffffu);
            if (!st->a_mask) c = (c & 0xffffffu) | (d0 & 0xff000000u);
            cp[x] = c;
            if (dtest && st->depth_mask) dp[x] = dv;
#undef AT
        }
    }
}

static void do_clear(const GOp *o, const GState *st, GTarget *t, int tx0, int ty0, int tx1, int ty1) {
    int x0 = o->bb[0] > tx0 ? o->bb[0] : tx0, x1 = o->bb[2] < tx1 ? o->bb[2] : tx1;
    int y0 = o->bb[1] > ty0 ? o->bb[1] : ty0, y1 = o->bb[3] < ty1 ? o->bb[3] : ty1;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            if (st->rgb_mask) t->color[(size_t)y * t->w + x] = o->color;
            if (st->depth_mask) t->depth[(size_t)y * t->w + x] = o->depth;
        }
}

static void do_lfb(const GOp *o, GTarget *t, int tx0, int ty0, int tx1, int ty1) {
    int x0 = o->bb[0] > tx0 ? o->bb[0] : tx0, x1 = o->bb[2] < tx1 ? o->bb[2] : tx1;
    int y0 = o->bb[1] > ty0 ? o->bb[1] : ty0, y1 = o->bb[3] < ty1 ? o->bb[3] : ty1;
    for (int y = y0; y < y1; y++) {
        int gy = (int)floorf(((float)y + 0.5f) / t->sy) - o->ly;
        if (gy < 0 || gy >= o->lh) continue;
        for (int x = x0; x < x1; x++) {
            int gx = (int)floorf(((float)x + 0.5f - t->ox) / t->sx) - o->lx;
            if (gx < 0 || gx >= o->lw) continue;
            uint32_t v = o->lfb[gy * o->lw + gx];
            if (v >> 24) t->color[(size_t)y * t->w + x] = v;
        }
    }
}

typedef struct { const GList *l; GTarget *t; Setup *su; int tw; } Job;

static void tile(void *ctx, size_t k) {
    const Job *j = ctx;
    int tx0 = (int)(k % (size_t)j->tw) * TILE, ty0 = (int)(k / (size_t)j->tw) * TILE;
    int tx1 = tx0 + TILE < j->t->w ? tx0 + TILE : j->t->w, ty1 = ty0 + TILE < j->t->h ? ty0 + TILE : j->t->h;
    for (unsigned i = 0; i < j->l->nops; i++) {
        const GOp *o = &j->l->ops[i];
        if (o->bb[2] <= tx0 || o->bb[0] >= tx1 || o->bb[3] <= ty0 || o->bb[1] >= ty1) continue;
        const GState *st = &j->l->states[o->state];
        if (o->kind == OP_TRI) { if (j->su[i].ok) draw_tri(o, &j->su[i], st, j->t, tx0, ty0, tx1, ty1); }
        else if (o->kind == OP_CLEAR) do_clear(o, st, j->t, tx0, ty0, tx1, ty1);
        else do_lfb(o, j->t, tx0, ty0, tx1, ty1);
    }
}

static void setup_chunk(void *ctx, size_t k) {
    const Job *j = ctx;
    unsigned n = j->l->nops, per = 256, a = (unsigned)k * per, b = a + per < n ? a + per : n;
    for (unsigned i = a; i < b; i++)
        if (j->l->ops[i].kind == OP_TRI) setup_tri(&j->l->ops[i], &j->l->states[j->l->ops[i].state], &j->su[i]);
}

void glide_raster(const GList *l, GTarget *t) {
    static Setup *su;
    static unsigned cap;
    if (!l->nops) return;
    if (u8f[255] == 0) for (int i = 0; i < 256; i++) u8f[i] = (float)i / 255;
    if (l->nops > cap) { cap = l->nops * 2; free(su); su = malloc(cap * sizeof *su); }
    int tw = (t->w + TILE - 1) / TILE, th = (t->h + TILE - 1) / TILE;
    Job j = { l, t, su, tw };
    dispatch_queue_t q = dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0);
    dispatch_apply_f((l->nops + 255) / 256, q, &j, setup_chunk);
    dispatch_apply_f((size_t)tw * th, q, &j, tile);
}
