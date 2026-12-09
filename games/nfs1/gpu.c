/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS SE (PC): the race's 3D picture drawn on the GPU (runtime/host/rows_vk). The game draws as before: between 0x43af80
 * and the end of 0x44b510 every routine that writes pixels into the big picture (render.c) records the rows it would
 * write instead, in the order the game draws them (painter's order, no depth); the GPU draws them at the next refresh.
 *
 * The writers, all 8-bit:
 *  - the textured quads 0x487180 / 0x486950 / 0x4aa600 (quads.c): affine rows; each texture is copied once a frame;
 *  - the span routines 0x4a070c / 0x4a02d8 (spans.c, the game's own polygon code when quads.c leaves a quad to it):
 *    rows of literal bytes;
 *  - the row copies through a column table 0x48cc49 (spans.c) and 0x48c89a (here, 255 transparent): sprites, the
 *    horizon panorama: literal bytes;
 *  - the rectangle fill 0x4829b0 (the sky's bands): one colour a row;
 *  - the darkening rows 0x49f13c (shadows: dst = table 0x4c6604[dst]): rows that read the destination, so the rows
 *    before them are drawn first (a break); 0x4aa600's colour 254 likewise;
 *  - the shape blit 0x496510 when called otherwise: drawn twice on the rectangle, filled with 0 and with 255; the bytes
 *    the same both times are the ones written.
 * The big picture in guest memory is not written. Frames the game draws only for its timing (fps60.c, hidden) record
 * nothing. The back buffer's 3D area gets one colour (the sentinel, render.c) so the 2D drawn over it is told apart.
 *
 * NFSPC_ROWS_CHECK=1 (test): the big picture is filled with a canary before the pass and any byte changed after it (a
 * writer not recorded) is reported, with the writers' counts; the fills are compared with the game's on CPU frames.
 * NFSPC_ROWS_CHECK=2 (test): every frame is drawn both ways, recorded and into the big picture, so the GPU's picture and
 * the CPU's of the same moment can be compared (render.c: NFSPC_NFS1_SHOT writes both). */
#include "../../runtime/win32/win32.h"
#include "../../runtime/host/host.h"
#include "nfs1_rows.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void orig_f_004829b0(X86 *c);
void orig_f_0048c89a(X86 *c);
void orig_f_0049f13c(X86 *c);
void orig_f_00496510(X86 *c);

enum { G_CLIP_X0 = 0x4c78bc, G_CLIP_Y0 = 0x4c78c0, G_CLIP_X1 = 0x4c78c4, G_CLIP_Y1 = 0x4c78c8, G_DEPTH = 0x4c78cc,
       G_ROWTAB = 0x4c78dc, G_PIXELS = 0x4c78e0, G_COLTAB = 0x4c7960, G_COLSRC = 0x4c7964, G_SHADE = 0x4c6604 };
enum { CANARY = 0xa5 };

int nfs1_capturing;
int nfs1_gpu_both;                   /* test: the pixels are written as well */
static RowsFrame *F;                 /* this frame's rows; NULL: the pass is dropped (a hidden frame) */
static RowsFrame *pending;           /* recorded, waiting for the 2D (render.c compose) */
static uint32_t big_base, big_pitch, big_h;
static int check = -1;
static unsigned n_edge_rows, n_quad_rows, n_lit, n_fill, n_shade, n_blit, n_breaks;

/* ---- textures: copied into the frame's arena once each */
enum { TEX_SLOTS = 4096 };
static uint32_t tex_key[TEX_SLOTS], tex_at[TEX_SLOTS], tex_gen[TEX_SLOTS], gen = 1;
static uint32_t texture(uint32_t addr, uint32_t len) {
    uint32_t h = (addr * 2654435761u) >> 20;
    for (uint32_t i = 0; i < TEX_SLOTS; i++, h = (h + 1) & (TEX_SLOTS - 1)) {
        if (tex_gen[h] != gen) { tex_gen[h] = gen; tex_key[h] = addr; return tex_at[h] = rows_gpu_bytes(F, M + addr, len); }
        if (tex_key[h] == addr) return tex_at[h];
    }
    return rows_gpu_bytes(F, M + addr, len);
}

/* the 3D pass draws into the big picture now (it may draw into another bitmap meanwhile: that is drawn as usual) */
int nfs1_gpu_here(void) {
    if (!nfs1_capturing) return 0;
    if (rd32(G_PIXELS) == big_base) return 1;
    static int told;
    if (told++ < 5) x86_log("[nfs1] gpu: a draw into another bitmap (%08x) during the 3D pass\n", rd32(G_PIXELS));
    return 0;
}

static int at(uint32_t dst, int32_t *x, int32_t *y) {
    uint32_t off = dst - big_base;
    if (dst < big_base || off >= big_pitch * big_h) return 0;
    *y = (int32_t)(off / big_pitch);
    *x = (int32_t)(off % big_pitch);
    return 1;
}

void nfs1_row_gpu(const NfsRow *r, void *ctx) {
    (void)ctx;
    if (!F) return;
    RowsRow *o = rows_gpu_row(F);
    *o = *r;
    uint32_t lim = r->lim ? r->lim : r->stride * 256;
    if (lim > (1u << 22)) lim = 1u << 22;
    n_quad_rows++;
    /* The texels the row reads (u and v are each linear along it, so their ends bound them). At a quad's edge the
     * game reads a texel or so outside the texture and draws what is there; the GPU clamps to the texture. Such a row
     * gets its own copy of exactly the bytes it reads, with u moved by whole texels so its indices start at 0. */
    int64_t ua = r->u, ub = r->u + (int64_t)(r->n - 1) * r->du, va = r->v, vb = r->v + (int64_t)(r->n - 1) * r->dv;
    int64_t u0 = (ua < ub ? ua : ub) >> 16, u1 = (ua < ub ? ub : ua) >> 16;
    int64_t v0 = (va < vb ? va : vb) >> 16, v1 = (va < vb ? vb : va) >> 16;
    int64_t lo = v0 * r->stride + u0, hi = v1 * r->stride + u1;
    if (lo < 0 || hi >= (int64_t)lim) {
        int64_t nu = ua - lo * 65536, nu1 = ub - lo * 65536;
        if (hi - lo < (1 << 22) && nu >= INT32_MIN && nu <= INT32_MAX && nu1 >= INT32_MIN && nu1 <= INT32_MAX) {
            o->tex = rows_gpu_bytes(F, M + (uint32_t)(r->tex + (uint32_t)lo), (uint32_t)(hi - lo + 1));
            o->lim = (uint32_t)(hi - lo + 1);
            o->u = (int32_t)nu;
            n_edge_rows++;
            return;
        }
    }
    o->tex = texture(r->tex, lim);
    o->lim = lim;
}

int nfs1_gpu_bytes(uint32_t dst, const uint8_t *px, int n, int key) {
    int32_t x, y;
    if (!at(dst, &x, &y)) return 0;
    if (!F || n <= 0) return !nfs1_gpu_both;
    RowsRow *r = rows_gpu_row(F);
    r->y = y; r->x = x; r->n = n; r->mode = key ? ROWS_BYTES_KEY : ROWS_BYTES;
    r->tex = rows_gpu_bytes(F, px, (uint32_t)n);
    n_lit++;
    return !nfs1_gpu_both;
}

void nfs1_gpu_break(void) {
    if (!F) return;
    rows_gpu_break(F);
    n_breaks++;
}

static void row_of(int mode, uint32_t dst, int n, int colour) {
    int32_t x, y;
    if (!F || n <= 0 || !at(dst, &x, &y)) return;
    RowsRow *r = rows_gpu_row(F);
    r->y = y; r->x = x; r->n = n; r->mode = mode; r->u = colour;
}

/* ---- the pass (render.c) */
int nfs1_gpu_wanted(void);
int nfs1_gpu_pass_begin(int show, int w, int h, int k, int ow, int pitch, uint32_t base) {
    if (pending) { rows_gpu_cancel(pending); pending = NULL; }
    if (!nfs1_gpu_wanted()) return 0;
    F = NULL;
    if (show && !(F = rows_gpu_begin(w, h, k, ow, 480))) return 0;
    if (check < 0) check = getenv("NFSPC_ROWS_CHECK") ? atoi(getenv("NFSPC_ROWS_CHECK")) : 0;
    nfs1_gpu_both = check == 2;
    big_base = base; big_pitch = (uint32_t)pitch; big_h = (uint32_t)h;
    gen++;
    nfs1_capturing = 1;
    if (check == 1) memset(M + base, CANARY, (size_t)pitch * (size_t)h);
    return 1;
}

/* the pass ended: the frame waits for the 2D */
void nfs1_gpu_pass_end(void) {
    nfs1_capturing = 0;
    if (F) {
        for (int i = 0; i < 256; i++) F->shade[i] = M[G_SHADE + (uint32_t)i];
        pending = F;
    }
    if (check == 1 && F) {
        static unsigned frames;
        size_t bad = 0;
        int32_t x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
        for (uint32_t y = 0; y < big_h; y++) {
            const uint8_t *p = M + big_base + y * big_pitch;
            for (uint32_t x = 0; x < big_pitch; x++)
                if (p[x] != CANARY) {
                    bad++;
                    if ((int32_t)x < x0) x0 = (int32_t)x;
                    if ((int32_t)x > x1) x1 = (int32_t)x;
                    if ((int32_t)y < y0) y0 = (int32_t)y;
                    if ((int32_t)y > y1) y1 = (int32_t)y;
                }
        }
        if (bad) x86_log("[nfs1] gpu check: %zu bytes written outside the rows (x %d-%d, y %d-%d)\n", bad, x0, x1, y0, y1);
        if (++frames % 300 == 0)
            x86_log("[nfs1] gpu check: a frame: %u rows (%u quad rows, %u past a texture's ends, %u literal, %u fill, %u shade, %u blits), %u breaks, %u arena bytes\n",
                    F->nrows, n_quad_rows / 300, n_edge_rows / 300, n_lit / 300, n_fill / 300, n_shade / 300, n_blit / 300, n_breaks / 300, F->narena);
        if (frames % 300 == 0) n_quad_rows = n_edge_rows = n_lit = n_fill = n_shade = n_blit = n_breaks = 0;
    }
    F = NULL;
}

RowsFrame *nfs1_gpu_pending(void) { return pending; }
void nfs1_gpu_submit(void) { if (pending) rows_gpu_end(pending); pending = NULL; }
void nfs1_gpu_cancel(void) { if (pending) rows_gpu_cancel(pending); pending = NULL; }

/* ---- 0x48c89a(dst, src, n): dst[i] = src[table[i]] unless 255 (8-bit; the offsets as 0x48cc49's) */
void f_0048c89a(X86 *c) {
    if (rd8(G_DEPTH) > 8) { orig_f_0048c89a(c); return; }
    uint32_t sp = c->r[ESP];
    uint32_t dst = rd32(sp + 4) + rd32(G_PIXELS), src = rd32(sp + 8) + rd32(G_COLSRC), tab = rd32(G_COLTAB);
    int32_t n = (int32_t)rd32(sp + 12);
    const uint8_t *t = M + tab;
    if (nfs1_capturing && n > 0) {
        static uint8_t row[1 << 16];
        if (n > (int32_t)sizeof row) n = (int32_t)sizeof row;
        for (int32_t i = 0; i < n; i++) { uint32_t o; memcpy(&o, t + 4 * i, 4); row[i] = M[src + o]; }
        if (nfs1_gpu_bytes(dst, row, n, 1)) { c->r[ESP] = sp + 4; return; }
    }
    uint8_t *d = M + dst;
    for (int32_t i = 0; i < n; i++) {
        uint32_t o;
        memcpy(&o, t + 4 * i, 4);
        uint8_t px = M[src + o];
        if (px != 0xff) d[i] = px;
    }
    c->r[ESP] = sp + 4;
}

/* ---- 0x4829b0(x, y, w, h, colour): a rectangle of one colour, through 0x496510 (clipped as it clips: w and h 16 bit) */
static int clip_rect(int32_t *x, int32_t *y, int32_t *w, int32_t *h) {
    int32_t d = (int32_t)rd32(G_CLIP_Y0) - *y;
    if (d > 0) { *y += d; *h -= d; }
    d = *y + *h - (int32_t)rd32(G_CLIP_Y1);
    if (d > 0) *h -= d;
    d = (int32_t)rd32(G_CLIP_X0) - *x;
    if (d > 0) { *x += d; *w -= d; }
    d = *w + *x - (int32_t)rd32(G_CLIP_X1);
    if (d > 0) *w -= d;
    return *w > 0 && *h > 0;
}
static uint32_t row_addr(int32_t y) { return rd32(G_PIXELS) + rd32(rd32(G_ROWTAB) + 4u * (uint32_t)y); }

void f_004829b0(X86 *c) {
    uint32_t sp = c->r[ESP];
    int32_t x = (int32_t)rd32(sp + 4), y = (int32_t)rd32(sp + 8);
    int32_t w = (int16_t)rd32(sp + 12), h = (int16_t)rd32(sp + 16);
    int colour = (int)(rd32(sp + 20) & 0xff);
    if (rd8(G_DEPTH) == 8 && nfs1_gpu_here()) {
        if (clip_rect(&x, &y, &w, &h))
            for (int32_t i = 0; i < h; i++) row_of(ROWS_FILL, row_addr(y + i) + (uint32_t)x, w, colour), n_fill++;
        if (!nfs1_gpu_both) { c->r[ESP] = sp + 4; return; }
        x = (int32_t)rd32(sp + 4); y = (int32_t)rd32(sp + 8); w = (int16_t)rd32(sp + 12); h = (int16_t)rd32(sp + 16);
    }
    if (check < 0) check = getenv("NFSPC_ROWS_CHECK") ? atoi(getenv("NFSPC_ROWS_CHECK")) : 0;
    orig_f_004829b0(c);
    if (check && rd8(G_DEPTH) == 8 && clip_rect(&x, &y, &w, &h)) {   /* test: the game's fill is what is recorded */
        static int told;
        for (int32_t i = 0; i < h && told < 10; i++) {
            const uint8_t *p = M + row_addr(y + i) + x;
            for (int32_t j = 0; j < w; j++)
                if (p[j] != colour) { x86_log("[nfs1] gpu check: fill differs at %d,%d\n", x + j, y + i); told++; break; }
        }
    }
}

/* ---- 0x49f13c(xl[], xr[], y0, n): rows y0.. of dst = table[dst] from xl to xr (at least one row) */
void f_0049f13c(X86 *c) {
    if (rd8(G_DEPTH) == 0x10 || !nfs1_gpu_here()) { orig_f_0049f13c(c); return; }
    uint32_t sp = c->r[ESP];
    uint32_t xl = rd32(sp + 4), xr = rd32(sp + 8);
    int32_t y = (int32_t)rd32(sp + 12), n = (int32_t)rd32(sp + 16);
    nfs1_gpu_break();
    do {
        int32_t a = (int32_t)rd32(xl), b = (int32_t)rd32(xr);
        if (b - a + 1 > 0) row_of(ROWS_SHADE, row_addr(y) + (uint32_t)a, b - a + 1, 0), n_shade++;
        xl += 4; xr += 4; y++;
    } while (--n > 0);
    nfs1_gpu_break();
    if (nfs1_gpu_both) { orig_f_0049f13c(c); return; }
    c->r[ESP] = sp + 4;
}

/* ---- 0x496510(eax = shape, edx = x, ebx = y, ecx = mode): a shape at x, y (its width and height at +4, +6) */
void f_00496510(X86 *c) {
    if (!F || rd8(G_DEPTH) != 8 || !nfs1_gpu_here()) { orig_f_00496510(c); return; }
    uint32_t shape = c->r[EAX];
    int32_t x = (int32_t)c->r[EDX], y = (int32_t)c->r[EBX];
    int32_t w = (int16_t)(rd32(shape + 4) & 0xffff), h = (int16_t)(rd32(shape + 4) >> 16);
    n_blit++;
    if (!clip_rect(&x, &y, &w, &h)) { orig_f_00496510(c); return; }
    uint32_t regs[8];
    memcpy(regs, c->r, sizeof regs);
    size_t sz = (size_t)w * (size_t)h;
    uint8_t *a = malloc(sz * 3), *b = a + sz, *keep = b + sz;
    for (int32_t i = 0; i < h; i++) memcpy(keep + (size_t)i * w, M + row_addr(y + i) + x, (size_t)w);
    for (int32_t i = 0; i < h; i++) memset(M + row_addr(y + i) + x, 0x00, (size_t)w);
    orig_f_00496510(c);
    for (int32_t i = 0; i < h; i++) memcpy(a + (size_t)i * w, M + row_addr(y + i) + x, (size_t)w);
    uint32_t after[8];
    memcpy(after, c->r, sizeof after);
    memcpy(c->r, regs, sizeof regs);
    for (int32_t i = 0; i < h; i++) memset(M + row_addr(y + i) + x, 0xff, (size_t)w);
    orig_f_00496510(c);
    for (int32_t i = 0; i < h; i++) {
        uint8_t *p = M + row_addr(y + i) + x;
        memcpy(b + (size_t)i * w, p, (size_t)w);
        memcpy(p, keep + (size_t)i * w, (size_t)w);
    }
    for (int32_t i = 0; i < h; i++) {           /* runs of bytes written the same both times */
        const uint8_t *ra = a + (size_t)i * w, *rb = b + (size_t)i * w;
        for (int32_t j = 0; j < w;) {
            if (ra[j] != rb[j]) { j++; continue; }
            int32_t s = j;
            while (j < w && ra[j] == rb[j]) j++;
            nfs1_gpu_bytes(row_addr(y + i) + (uint32_t)(x + s), ra + s, j - s, 0);
        }
    }
    free(a);
    if (nfs1_gpu_both) { memcpy(c->r, regs, sizeof regs); orig_f_00496510(c); return; }
    memcpy(c->r, after, sizeof after);
}
