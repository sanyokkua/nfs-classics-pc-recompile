/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS SE (PC): a native copy of the game's textured quad fillers, the race picture's largest cost once lifted.
 *
 * 0x487180 (opaque), 0x486950 (colour 255 transparent) and 0x4aa600 (255 transparent, 254 darkens the destination
 * through the 256-byte table at 0x4c6604) are the same code with another span routine (0x4a070c, 0x4a02d8, 0x4ac280).
 * Arguments (cdecl): shape (16-byte header: type byte, width at +4; texels at +0x10), uv[4] (16.16), xy[4] (pixels).
 *  - top = first vertex with the smallest y, bottom = first with the largest (vertex 2 to start with);
 *  - the walking direction d = +1 or -1 from the slopes of the two edges at the top;
 *  - left edges walk from the top by -d, right edges by +d. Each edge fills per-row tables for rows y0..y1 (n = y1 - y0
 *    + 1 rows, the step divided by n): x as 16.16 >> 16, u and v as 16.16; the first value is offset by one step on the
 *    side the x step points to (the left edge when it goes left, the right edge when it goes right);
 *  - each row from max(top, clip y0) to min(bottom, clip y1 - 1): n = xR - xL + 1. An empty row flips d and builds
 *    the tables again (once; a second empty row ends the polygon). du = (uR - uL) / n, dv likewise; the left end is
 *    clipped to clip x0 (u and v stepped), the right end to clip x1;
 *  - texel j of a row: shape + 0x10 + ((v + j dv) >> 16) * stride + ((u + j du) >> 16) (8-bit texels).
 * The tables cover any picture height, so a big race picture needs no bands here. Rows go to a sink: the pixels (the
 * CPU path) or the GPU's row list (gpu.c). 16-bit pictures or textures: the game's routine.
 *
 * NFSPC_QUAD_CHECK=1 (test): the first 100000 calls run both and compare the bytes of the rows they touch. */
#include "../../runtime/win32/win32.h"
#include "nfs1_rows.h"
#include <stdlib.h>
#include <string.h>

enum { G_CLIP_X0 = 0x4c78bc, G_CLIP_Y0 = 0x4c78c0, G_CLIP_X1 = 0x4c78c4, G_CLIP_Y1 = 0x4c78c8, G_DEPTH = 0x4c78cc,
       G_ROWTAB = 0x4c78dc, G_PIXELS = 0x4c78e0, G_TYPE_BITS = 0x4c7c50, G_SHADE = 0x4c6604 };
enum { ROWS = 8192 };

static int32_t xl_t[ROWS], xr_t[ROWS], ul_t[ROWS], ur_t[ROWS], vl_t[ROWS], vr_t[ROWS];
static int32_t clip_y0, clip_y1;

static int32_t edge_x(int32_t *t, int32_t y0, int32_t n, int32_t x0, int32_t x1, int left) {
    if (y0 >= clip_y1 || y0 + n < clip_y0) return 0;
    int32_t step = (int32_t)((uint32_t)(x1 - x0) << 16) / n;
    int32_t x = (int32_t)((uint32_t)x0 << 16) + (left ? (step < 0 ? step : 0) : (step > 0 ? step : 0));
    if (y0 < clip_y0) { x += step * (clip_y0 - y0); n -= clip_y0 - y0; y0 = clip_y0; }
    if (y0 + n >= clip_y1) n = clip_y1 - y0;
    for (int32_t i = 0; i < n; i++, x += step) t[y0 + i] = x >> 16;
    return step;
}

static void edge_a(int32_t *t, int32_t y0, int32_t n, int32_t a0, int32_t a1, int32_t dir, int left) {
    if (y0 >= clip_y1 || y0 + n < clip_y0) return;
    int32_t step = (a1 - a0) / n;
    int32_t a = a0 + (left ? (dir < 0 ? step : 0) : (dir > 0 ? step : 0));
    if (y0 < clip_y0) { a += step * (clip_y0 - y0); n -= clip_y0 - y0; y0 = clip_y0; }
    if (y0 + n >= clip_y1) n = clip_y1 - y0;
    for (int32_t i = 0; i < n; i++, a += step) t[y0 + i] = a;
}

static void build(const int32_t *x, const int32_t *y, const int32_t *u, const int32_t *v, int top, int bot, int d) {
    for (int cur = top; cur != bot;) {
        int nx = (cur - d) & 3;
        int32_t n = y[nx] - y[cur] + 1;
        if (n > 0) {
            int32_t dir = edge_x(xl_t, y[cur], n, x[cur], x[nx], 1);
            edge_a(ul_t, y[cur], n, u[cur], u[nx], dir, 1);
            edge_a(vl_t, y[cur], n, v[cur], v[nx], dir, 1);
        }
        cur = nx;
    }
    for (int cur = top; cur != bot;) {
        int nx = (cur + d) & 3;
        int32_t n = y[nx] - y[cur] + 1;
        if (n > 0) {
            int32_t dir = edge_x(xr_t, y[cur], n, x[cur], x[nx], 0);
            edge_a(ur_t, y[cur], n, u[cur], u[nx], dir, 0);
            edge_a(vr_t, y[cur], n, v[cur], v[nx], dir, 0);
        }
        cur = nx;
    }
}

/* the rows of one quad, in drawing order; 0 when the game's routine must draw it */
int nfs1_quad_rows(uint32_t shape, uint32_t uvp, uint32_t xyp, int mode, nfs1_row_sink sink, void *ctx) {
    if (rd8(G_DEPTH) > 8) return 0;
    int type = rd8(shape) & 0x7f;
    int bits = rd8(G_TYPE_BITS + (uint32_t)type);
    if (((bits + 1) & 0xfe) != 8) return 0;
    int32_t width = (int16_t)(rd32(shape + 2) >> 16);
    int32_t stride = (bits * width + 7) / 8;      /* 0x49f530 (8-bit texels: 15 -> 16 does not apply) */
    clip_y0 = (int32_t)rd32(G_CLIP_Y0);
    clip_y1 = (int32_t)rd32(G_CLIP_Y1);
    if (clip_y1 > ROWS) return 0;
    int32_t x[4], y[4], u[4], v[4];
    for (int i = 0; i < 4; i++) {
        x[i] = (int32_t)rd32(xyp + 8u * i); y[i] = (int32_t)rd32(xyp + 8u * i + 4);
        u[i] = (int32_t)rd32(uvp + 8u * i); v[i] = (int32_t)rd32(uvp + 8u * i + 4);
    }
    int top = 0, bot = 2;
    int32_t ymin = y[0], ymax = y[2];
    for (int i = 0; i < 4; i++) {
        if (y[i] < ymin) { top = i; ymin = y[i]; }
        else if (y[i] > ymax) { bot = i; ymax = y[i]; }
    }
    if (ymin >= clip_y1 || ymax < clip_y0) return 1;
    int a = (top + 1) & 3, b = (top - 1) & 3;
    int32_t s1 = (int32_t)((uint32_t)(x[a] - x[top]) << 16) / (y[a] - y[top] + 1);
    int32_t s2 = (int32_t)((uint32_t)(x[b] - x[top]) << 16) / (y[b] - y[top] + 1);
    int d = s1 < s2 ? -1 : 1;
    build(x, y, u, v, top, bot, d);
    int32_t ys = ymin < clip_y0 ? clip_y0 : ymin, ye = ymax >= clip_y1 ? clip_y1 - 1 : ymax;
    int32_t cx0 = (int32_t)rd32(G_CLIP_X0), cx1 = (int32_t)rd32(G_CLIP_X1);
    int flipped = 0;
    int32_t height = (int16_t)(rd32(shape + 4) >> 16);
    NfsRow r = { .mode = mode, .tex = shape + 0x10, .stride = (uint32_t)stride,
                 .lim = height > 0 ? (uint32_t)(stride * height) : 0 };
    for (int32_t row = ys; row <= ye;) {
        int32_t n = xr_t[row] - xl_t[row] + 1;
        if (n <= 0) {
            if (flipped) return 1;
            flipped = 1;
            d = -d;
            build(x, y, u, v, top, bot, d);
            continue;
        }
        if (cx1 > xl_t[row] && cx0 <= xr_t[row]) {
            int32_t du = (ur_t[row] - ul_t[row]) / n, dv = (vr_t[row] - vl_t[row]) / n;
            int32_t uu = ul_t[row], vv = vl_t[row], xl = xl_t[row];
            if (xl < cx0) { uu += du * (cx0 - xl); vv += dv * (cx0 - xl); n -= cx0 - xl; xl = cx0; xl_t[row] = cx0; }
            if (xr_t[row] >= cx1) n -= xr_t[row] - cx1 + 1;
            if (n > 0) {
                r.y = row; r.x = xl; r.n = n; r.u = uu; r.v = vv; r.du = du; r.dv = dv;
                sink(&r, ctx);
            }
        }
        row++;
    }
    return 1;
}

/* the CPU sink: the span routines' bytes */
void nfs1_row_pixels(const NfsRow *r, void *ctx) {
    (void)ctx;
    uint8_t *d = M + rd32(G_PIXELS) + rd32(rd32(G_ROWTAB) + 4u * (uint32_t)r->y) + r->x;
    const uint8_t *shade = M + G_SHADE;
    int64_t u = r->u, v = r->v;
    for (int32_t j = 0; j < r->n; j++, u += r->du, v += r->dv) {
        uint8_t t = M[r->tex + (uint32_t)((int32_t)(v >> 16) * (int32_t)r->stride + (int32_t)(u >> 16))];
        switch (r->mode) {
        case ROW_OPAQUE: d[j] = t; break;
        case ROW_KEY: if (t != 0xff) d[j] = t; break;
        case ROW_KEY_SHADE: if (t < 0xfe) d[j] = t; else if (t == 0xfe) d[j] = shade[d[j]]; break;
        }
    }
}

static int check = -1;
static int compared, differed;

/* test: the game's routine and the native one on the same call; compares the rows in the clip rectangle */
static void compare(X86 *c, void (*game)(X86 *), uint32_t shape, uint32_t uvp, uint32_t xyp, int mode) {
    int32_t y0 = (int32_t)rd32(G_CLIP_Y0), y1 = (int32_t)rd32(G_CLIP_Y1);
    uint32_t pix = rd32(G_PIXELS), rowtab = rd32(G_ROWTAB);
    int32_t x1 = (int32_t)rd32(G_CLIP_X1);
    size_t rows = y1 > y0 ? (size_t)(y1 - y0) : 0, w = x1 > 0 ? (size_t)x1 : 0;
    uint8_t *before = malloc(rows * w + 1), *mine = malloc(rows * w + 1);
    for (size_t i = 0; i < rows; i++) memcpy(before + i * w, M + pix + rd32(rowtab + 4u * (uint32_t)(y0 + (int32_t)i)), w);
    int native = nfs1_quad_rows(shape, uvp, xyp, mode, nfs1_row_pixels, NULL);
    for (size_t i = 0; i < rows; i++) {
        uint8_t *p = M + pix + rd32(rowtab + 4u * (uint32_t)(y0 + (int32_t)i));
        memcpy(mine + i * w, p, w);
        memcpy(p, before + i * w, w);
    }
    uint32_t sp = c->r[ESP];
    game(c);
    c->r[ESP] = sp + 4;
    if (native) {
        compared++;
        for (size_t i = 0; i < rows; i++) {
            const uint8_t *p = M + pix + rd32(rowtab + 4u * (uint32_t)(y0 + (int32_t)i));
            if (memcmp(p, mine + i * w, w)) {
                if (differed++ < 20) {
                    size_t k = 0;
                    while (p[k] == mine[i * w + k]) k++;
                    x86_log("[nfs1] quad check: mode %d row %d x %zu: game %02x native %02x\n", mode, y0 + (int)i, k, p[k],
                            mine[i * w + k]);
                }
                break;
            }
        }
    }
    free(before);
    free(mine);
    if (check == 1) x86_log("[nfs1] quad check: %d quads compared, %d differ\n", compared, differed);
}

int nfs1_quad(X86 *c, void (*game)(X86 *), int mode, nfs1_row_sink sink, void *ctx) {
    uint32_t sp = c->r[ESP];
    uint32_t shape = rd32(sp + 4), uvp = rd32(sp + 8), xyp = rd32(sp + 12);
    if (check < 0) check = getenv("NFSPC_QUAD_CHECK") ? 100000 : 0;
    if (check > 0 && sink == nfs1_row_pixels) {
        compare(c, game, shape, uvp, xyp, mode);
        check--;
        return 1;
    }
    if (!nfs1_quad_rows(shape, uvp, xyp, mode, sink, ctx)) return 0;
    c->r[ESP] = sp + 4;
    return 1;
}
