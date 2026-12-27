/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * DirectDraw 1 (DirectX 2/3 era; IDirectDraw2 too) for software-rendered games: surfaces are plain memory in guest space, Lock hands the
 * game a pointer, Flip/Blt to the primary surface presents the frame through the host. Written from the DirectX SDK
 * documentation (interface layouts and structure offsets). Methods the game never calls stop with their name. */
#include "win32.h"
#include "../host/host.h"

#include <stdlib.h>
#include <string.h>

/* DDSURFACEDESC (v1, 108 bytes) */
enum { SD_SIZE = 0, SD_FLAGS = 4, SD_HEIGHT = 8, SD_WIDTH = 12, SD_PITCH = 16, SD_BACKCOUNT = 20, SD_SURFACE = 36,
       SD_CKSRCBLT = 64, SD_PF = 72, SD_CAPS = 104, SD_BYTES = 108 };
enum { DDSD_CAPS = 1, DDSD_HEIGHT = 2, DDSD_WIDTH = 4, DDSD_PITCH = 8, DDSD_BACKBUFFERCOUNT = 0x20,
       DDSD_LPSURFACE = 0x800, DDSD_PIXELFORMAT = 0x1000, DDSD_CKSRCBLT = 0x10000 };
enum { DDSCAPS_BACKBUFFER = 4, DDSCAPS_COMPLEX = 8, DDSCAPS_FLIP = 0x10, DDSCAPS_FRONTBUFFER = 0x20,
       DDSCAPS_OFFSCREENPLAIN = 0x40, DDSCAPS_PRIMARYSURFACE = 0x200, DDSCAPS_SYSTEMMEMORY = 0x800,
       DDSCAPS_VIDEOMEMORY = 0x4000 };
enum { DDPF_PALETTEINDEXED8 = 0x20, DDPF_RGB = 0x40 };
enum { DDBLT_COLORFILL = 0x400, DDBLT_KEYSRC = 0x8000, DDBLT_KEYSRCOVERRIDE = 0x10000 };
enum { DDBLTFAST_SRCCOLORKEY = 1 };
#define DDERR_NOTFOUND 0x887600ffu
#define DDERR_INVALIDPARAMS 0x80070057u

typedef struct Surface {
    uint32_t obj;                 /* the guest COM object */
    int w, h, bpp, pitch;
    uint32_t mem;                 /* guest address of the pixels */
    uint32_t caps;
    uint32_t back;                /* attached back buffer (COM object) for a flip chain */
    uint32_t palette;             /* IDirectDrawPalette COM object */
    uint32_t ck_lo, ck_hi;
    int has_ck;
} Surface;

typedef struct { uint8_t e[256][4]; } Palette;

static int mode_w = 640, mode_h = 480, mode_bpp = 8;
static uint32_t vt_dd, vt_dd2, vt_surf, vt_surf3, vt_pal, vt_clip;
static Surface *primary;

static Surface *S(uint32_t obj) { return com_host(obj); }

/* PC_DUMP_SURFACES=dir: at exit every surface is written as dir/surf_<obj>.ppm (with the primary's palette) */
#define MAX_SURF 256
static Surface *all_surf[MAX_SURF];
static int nsurf;

static void dump_surfaces(void) {
    const char *dir = pc_env("DUMP_SURFACES");
    if (!dir) return;
    Palette *p = primary && primary->palette ? com_host(primary->palette) : NULL;
    for (int k = 0; k < nsurf; k++) {
        Surface *s = all_surf[k];
        if (s->bpp != 8) continue;
        char path[1200];
        snprintf(path, sizeof path, "%s/surf_%08x%s.ppm", dir, s->obj, s == primary ? "_primary" : "");
        FILE *f = fopen(path, "wb");
        if (!f) continue;
        fprintf(f, "P6\n%d %d\n255\n", s->w, s->h);
        for (int y = 0; y < s->h; y++)
            for (int x = 0; x < s->w; x++) {
                uint8_t i = M[s->mem + (uint32_t)(y * s->pitch + x)];
                uint8_t rgb[3] = { p ? p->e[i][0] : i, p ? p->e[i][1] : i, p ? p->e[i][2] : i };
                fwrite(rgb, 1, 3, f);
            }
        fclose(f);
    }
}

static void unimpl(X86 *c) {
    x86_fatal("DirectDraw method %s is not implemented (return address %08x)", x86_current_thunk, rd32(c->r[ESP]));
}

/* ---- presenting */
int (*ddraw_present_hook)(const uint8_t *px, int pitch, const uint32_t palette[256]);

static void present_now(void) {
    if (!primary) return;
    uint8_t *px = M + primary->mem;
    if (primary->bpp == 8) {
        uint32_t pal[256];
        Palette *p = primary->palette ? com_host(primary->palette) : NULL;
        for (int i = 0; i < 256; i++)
            pal[i] = p ? (uint32_t)p->e[i][0] | (uint32_t)p->e[i][1] << 8 | (uint32_t)p->e[i][2] << 16 | 0xff000000u
                       : (uint32_t)i * 0x010101u | 0xff000000u;
        if (ddraw_present_hook && ddraw_present_hook(px, primary->pitch, pal)) return;
        host_present8(px, primary->pitch, pal);
    } else if (primary->bpp == 16) {
        host_present16((const uint16_t *)px, primary->pitch, 1);
    }
}

/* A game frame can touch the primary many times (one game in a race: 7 Lock/Unlock pairs and a palette set per frame).
 * Between ddraw_frame_begin and ddraw_frame_end (called by the game layer around its frame function) those only mark
 * the picture changed; the frame end presents it once. Outside, every change shows at once (menus, movies, fades). */
static int frame_depth, frame_dirty;
static void present(void) {
    if (frame_depth) { frame_dirty = 1; return; }
    present_now();
}
void ddraw_frame_begin(void) { frame_depth++; }
void ddraw_frame_end_discard(void) {
    if (frame_depth > 0 && --frame_depth == 0) frame_dirty = 0;
}
void ddraw_frame_end(void) {
    if (frame_depth > 0 && --frame_depth == 0 && frame_dirty) {
        frame_dirty = 0;
        present_now();
    }
}

/* ---- surfaces */
static uint32_t new_surface(int w, int h, int bpp, uint32_t caps) {
    Surface *s = calloc(1, sizeof *s);
    s->w = w;
    s->h = h;
    s->bpp = bpp;
    s->pitch = (w * bpp / 8 + 3) & ~3;
    s->mem = x86_alloc((uint32_t)(s->pitch * h), 4096);
    s->caps = caps;
    s->obj = com_new(vt_surf, 0, s);
    if (nsurf < MAX_SURF) all_surf[nsurf++] = s;
    return s->obj;
}

static void write_pf(uint32_t pf, int bpp) {
    memset(M + pf, 0, 32);
    wr32(pf, 32);
    if (bpp == 8) {
        wr32(pf + 4, DDPF_RGB | DDPF_PALETTEINDEXED8);
        wr32(pf + 12, 8);
    } else {
        wr32(pf + 4, DDPF_RGB);
        wr32(pf + 12, (uint32_t)bpp);
        if (bpp == 16) { wr32(pf + 16, 0xf800); wr32(pf + 20, 0x07e0); wr32(pf + 24, 0x001f); }
        else { wr32(pf + 16, 0xff0000); wr32(pf + 20, 0xff00); wr32(pf + 24, 0xff); }
    }
}

static void fill_desc(Surface *s, uint32_t d) {
    memset(M + d, 0, SD_BYTES);
    wr32(d + SD_SIZE, SD_BYTES);
    wr32(d + SD_FLAGS, DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_LPSURFACE);
    wr32(d + SD_HEIGHT, (uint32_t)s->h);
    wr32(d + SD_WIDTH, (uint32_t)s->w);
    wr32(d + SD_PITCH, (uint32_t)s->pitch);
    wr32(d + SD_SURFACE, s->mem);
    write_pf(d + SD_PF, s->bpp);
    wr32(d + SD_CAPS, s->caps);
}

static void DD_CreateSurface(X86 *c) {
    uint32_t d = ARG(1), out = ARG(2);
    /* one game leaves DDSD_CAPS out of dwFlags yet fills ddsCaps (primary + flip chain): read ddsCaps always */
    uint32_t fl = rd32(d + SD_FLAGS), caps = rd32(d + SD_CAPS);
    int w = (fl & DDSD_WIDTH) ? (int)rd32(d + SD_WIDTH) : mode_w;
    int h = (fl & DDSD_HEIGHT) ? (int)rd32(d + SD_HEIGHT) : mode_h;
    int bpp = (fl & DDSD_PIXELFORMAT) ? (int)rd32(d + SD_PF + 12) : mode_bpp;
    if (caps & DDSCAPS_PRIMARYSURFACE) { w = mode_w; h = mode_h; bpp = mode_bpp; }
    TRACE("IDirectDraw::CreateSurface flags %x caps %x %dx%d %d bpp backbuffers %u", fl, caps, w, h, bpp,
          (fl & DDSD_BACKBUFFERCOUNT) ? rd32(d + SD_BACKCOUNT) : 0);
    uint32_t o = new_surface(w, h, bpp, caps | ((caps & DDSCAPS_PRIMARYSURFACE) ? DDSCAPS_FRONTBUFFER : 0) |
                                         DDSCAPS_VIDEOMEMORY);
    Surface *s = S(o);
    if (caps & DDSCAPS_PRIMARYSURFACE) {
        primary = s;
        host_set_mode(w, h, bpp);
    }
    if ((fl & DDSD_BACKBUFFERCOUNT) && rd32(d + SD_BACKCOUNT)) {
        unsigned n = rd32(d + SD_BACKCOUNT);
        Surface *prev = s;
        for (unsigned k = 0; k < n; k++) {
            uint32_t b = new_surface(w, h, bpp, DDSCAPS_BACKBUFFER | DDSCAPS_FLIP | DDSCAPS_COMPLEX |
                                                DDSCAPS_VIDEOMEMORY);
            prev->back = b;
            prev = S(b);
        }
        s->caps |= DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    }
    if (fl & DDSD_CKSRCBLT) { s->ck_lo = rd32(d + SD_CKSRCBLT); s->ck_hi = rd32(d + SD_CKSRCBLT + 4); s->has_ck = 1; }
    wr32(out, o);
    RET(c, 4, DD_OK);
}

static void Surf_GetAttachedSurface(X86 *c) {
    Surface *s = S(ARG(0));
    uint32_t out = ARG(2);
    if (!s->back) { RET(c, 3, DDERR_NOTFOUND); return; }
    wr32(out, s->back);
    wr32(s->back + 4, rd32(s->back + 4) + 1);
    RET(c, 3, DD_OK);
}

static void Surf_Lock(X86 *c) {
    Surface *s = S(ARG(0));
    uint32_t rect = ARG(1), d = ARG(2);
    fill_desc(s, d);
    if (rect) {
        int x = (int)rd32(rect), y = (int)rd32(rect + 4);
        wr32(d + SD_SURFACE, s->mem + (uint32_t)(y * s->pitch + x * s->bpp / 8));
    }
    RET(c, 5, DD_OK);
}

static void Surf_Unlock(X86 *c) {
    Surface *s = S(ARG(0));
    RET(c, 2, DD_OK);
    if (s == primary) present();
}

static void Surf_Flip(X86 *c) {
    Surface *s = S(ARG(0));
    uint32_t target = ARG(1);
    RET(c, 3, DD_OK);
    if (!s->back) return;
    /* rotate the memory of the chain: front gets the back buffer's picture */
    Surface *b = target ? S(target) : S(s->back);
    uint32_t m = s->mem;
    s->mem = b->mem;
    b->mem = m;
    present();
}

static int clip_rect(uint32_t r, int w, int h, int *x0, int *y0, int *x1, int *y1) {
    if (r) { *x0 = (int)rd32(r); *y0 = (int)rd32(r + 4); *x1 = (int)rd32(r + 8); *y1 = (int)rd32(r + 12); }
    else { *x0 = 0; *y0 = 0; *x1 = w; *y1 = h; }
    if (*x0 < 0) *x0 = 0;
    if (*y0 < 0) *y0 = 0;
    if (*x1 > w) *x1 = w;
    if (*y1 > h) *y1 = h;
    return *x1 > *x0 && *y1 > *y0;
}

static void copy_rect(Surface *d, int dx0, int dy0, int dx1, int dy1, Surface *s, int sx0, int sy0, int sx1, int sy1,
                      int keyed, uint32_t key) {
    int bp = d->bpp / 8, dw = dx1 - dx0, dh = dy1 - dy0, sw = sx1 - sx0, sh = sy1 - sy0;
    for (int y = 0; y < dh; y++) {
        int sy = sy0 + (sh == dh ? y : y * sh / dh);
        uint8_t *dp = M + d->mem + (uint32_t)((dy0 + y) * d->pitch + dx0 * bp);
        uint8_t *sp = M + s->mem + (uint32_t)(sy * s->pitch);
        if (!keyed && sw == dw && s->bpp == d->bpp) {
            memmove(dp, sp + sx0 * bp, (size_t)(dw * bp));
            continue;
        }
        for (int x = 0; x < dw; x++) {
            int sx = sx0 + (sw == dw ? x : x * sw / dw);
            if (bp == 1) {
                uint8_t v = sp[sx];
                if (!keyed || v != (uint8_t)key) dp[x] = v;
            } else if (bp == 2) {
                uint16_t v;
                memcpy(&v, sp + 2 * sx, 2);
                if (!keyed || v != (uint16_t)key) memcpy(dp + 2 * x, &v, 2);
            } else {
                uint32_t v;
                memcpy(&v, sp + 4 * sx, 4);
                if (!keyed || v != key) memcpy(dp + 4 * x, &v, 4);
            }
        }
    }
}

static void fill(Surface *d, int x0, int y0, int x1, int y1, uint32_t color) {
    int bp = d->bpp / 8;
    for (int y = y0; y < y1; y++) {
        uint8_t *dp = M + d->mem + (uint32_t)(y * d->pitch + x0 * bp);
        if (bp == 1) memset(dp, (int)(color & 0xff), (size_t)(x1 - x0));
        else for (int x = 0; x < x1 - x0; x++) memcpy(dp + x * bp, &color, (size_t)bp);
    }
}

static void Surf_Blt(X86 *c) {
    Surface *d = S(ARG(0));
    uint32_t drect = ARG(1), src = ARG(2), srect = ARG(3), flags = ARG(4), fx = ARG(5);
    RET(c, 6, DD_OK);
    int dx0, dy0, dx1, dy1;
    if (!clip_rect(drect, d->w, d->h, &dx0, &dy0, &dx1, &dy1)) return;
    if (flags & DDBLT_COLORFILL) {
        fill(d, dx0, dy0, dx1, dy1, rd32(fx + 80));
    } else if (src) {
        Surface *s = S(src);
        int sx0, sy0, sx1, sy1;
        if (!clip_rect(srect, s->w, s->h, &sx0, &sy0, &sx1, &sy1)) return;
        int keyed = (flags & DDBLT_KEYSRC) && s->has_ck;
        uint32_t key = s->ck_lo;
        if (flags & DDBLT_KEYSRCOVERRIDE) { keyed = 1; key = rd32(fx + 0x5c); }
        copy_rect(d, dx0, dy0, dx1, dy1, s, sx0, sy0, sx1, sy1, keyed, key);
    }
    if (d == primary) present();
}

static void Surf_BltFast(X86 *c) {
    Surface *d = S(ARG(0));
    int x = (int)ARG(1), y = (int)ARG(2);
    uint32_t src = ARG(3), srect = ARG(4), trans = ARG(5);
    RET(c, 6, DD_OK);
    Surface *s = S(src);
    int sx0, sy0, sx1, sy1;
    if (!clip_rect(srect, s->w, s->h, &sx0, &sy0, &sx1, &sy1)) return;
    int w = sx1 - sx0, h = sy1 - sy0;
    if (x + w > d->w) w = d->w - x;
    if (y + h > d->h) h = d->h - y;
    if (w <= 0 || h <= 0 || x < 0 || y < 0) return;
    copy_rect(d, x, y, x + w, y + h, s, sx0, sy0, sx0 + w, sy0 + h, (trans & DDBLTFAST_SRCCOLORKEY) && s->has_ck,
              s->ck_lo);
    if (d == primary) present();
}

static void Surf_SetPalette(X86 *c) {
    Surface *s = S(ARG(0));
    s->palette = ARG(1);
    TRACE("IDirectDrawSurface::SetPalette %08x", ARG(1));
    RET(c, 2, DD_OK);
}

static void Surf_GetPalette(X86 *c) {
    Surface *s = S(ARG(0));
    wr32(ARG(1), s->palette);
    RET(c, 2, s->palette ? DD_OK : 0x88760083u /* DDERR_NOPALETTEATTACHED */);
}

static void Surf_SetColorKey(X86 *c) {
    Surface *s = S(ARG(0));
    uint32_t ck = ARG(2);
    if (ck) { s->ck_lo = rd32(ck); s->ck_hi = rd32(ck + 4); s->has_ck = 1; } else s->has_ck = 0;
    RET(c, 3, DD_OK);
}

static void Surf_GetSurfaceDesc(X86 *c) { fill_desc(S(ARG(0)), ARG(1)); RET(c, 2, DD_OK); }
static void Surf_GetCaps(X86 *c) { wr32(ARG(1), S(ARG(0))->caps); RET(c, 2, DD_OK); }
static void Surf_GetPixelFormat(X86 *c) { write_pf(ARG(1), S(ARG(0))->bpp); RET(c, 2, DD_OK); }
static void Surf_IsLost(X86 *c) { RET(c, 1, DD_OK); }
static void Surf_Restore(X86 *c) { RET(c, 1, DD_OK); }
static void Surf_GetBltStatus(X86 *c) { RET(c, 2, DD_OK); }
static void Surf_GetFlipStatus(X86 *c) { RET(c, 2, DD_OK); }
static void Surf_SetClipper(X86 *c) { RET(c, 2, DD_OK); }
static void Surf_QueryInterface(X86 *c) { wr32(ARG(2), 0); RET(c, 3, E_NOINTERFACE); }
/* a surface answers IDirectDrawSurface3 ({DA044E00-69B2-11D0-A1D5-00AA00B8DFBB}; DirectX 5's version check) with the
 * same surface behind the longer interface */
static void Surf3_QueryInterface(X86 *c) {
    uint32_t iid = ARG(1);
    TRACE("IDirectDrawSurface::QueryInterface %08x", rd32(iid));
    if (rd32(iid) == 0xda044e00u && rd32(iid + 4) == 0x11d069b2u) {
        wr32(ARG(2), com_new(vt_surf3, 0, com_host(ARG(0))));
        RET(c, 3, DD_OK);
        return;
    }
    wr32(ARG(2), 0);
    RET(c, 3, E_NOINTERFACE);
}

/* ---- palettes (PALETTEENTRY: r, g, b, flags) */
static void DD_CreatePalette(X86 *c) {
    uint32_t entries = ARG(2), out = ARG(3);
    Palette *p = calloc(1, sizeof *p);
    if (entries) memcpy(p->e, M + entries, sizeof p->e);
    wr32(out, com_new(vt_pal, 0, p));
    TRACE("IDirectDraw::CreatePalette flags %x", ARG(1));
    RET(c, 5, DD_OK);                    /* this, flags, entries, out, outer */
}

static void Pal_SetEntries(X86 *c) {
    uint32_t self = ARG(0);
    Palette *p = com_host(self);
    uint32_t start = ARG(2), n = ARG(3), e = ARG(4);
    if (start < 256) {
        if (n > 256 - start) n = 256 - start;
        memcpy(p->e[start], M + e, 4 * n);
    }
    RET(c, 5, DD_OK);
    if (primary && primary->palette == self) present();   /* a palette change shows at once on the hardware */
}

static void Pal_GetEntries(X86 *c) {
    Palette *p = com_host(ARG(0));
    uint32_t start = ARG(2), n = ARG(3), e = ARG(4);
    if (start < 256) {
        if (n > 256 - start) n = 256 - start;
        memcpy(M + e, p->e[start], 4 * n);
    }
    RET(c, 5, DD_OK);
}

static void Pal_GetCaps(X86 *c) { wr32(ARG(1), 0x4 /* DDPCAPS_8BIT */); RET(c, 2, DD_OK); }

/* ---- IDirectDraw */
/* IDirectDraw2 (IID {B3A6F3E0-2B43-11CF-A2DE-00AA00B93356}): the same object with SetDisplayMode's refresh rate and
 * flags and GetAvailableVidMem (one game asks for it to check for DirectX 5) */
static void DD_QueryInterface(X86 *c) {
    uint32_t iid = ARG(1);
    TRACE("IDirectDraw::QueryInterface %08x", rd32(iid));
    if (rd32(iid) == 0xb3a6f3e0u && rd32(iid + 4) == 0x11cf2b43u) {
        wr32(ARG(2), com_new(vt_dd2, 0, NULL));
        RET(c, 3, DD_OK);
        return;
    }
    wr32(ARG(2), 0);
    RET(c, 3, E_NOINTERFACE);
}
static void DD2_SetDisplayMode(X86 *c) {
    mode_w = (int)ARG(1);
    mode_h = (int)ARG(2);
    mode_bpp = (int)ARG(3);
    TRACE("IDirectDraw2::SetDisplayMode %dx%d %d bpp", mode_w, mode_h, mode_bpp);
    RET(c, 6, DD_OK);
}
static void DD2_GetAvailableVidMem(X86 *c) {
    if (ARG(2)) wr32(ARG(2), 64u << 20);
    if (ARG(3)) wr32(ARG(3), 64u << 20);
    RET(c, 4, DD_OK);
}

static void DD_SetCooperativeLevel(X86 *c) {
    TRACE("IDirectDraw::SetCooperativeLevel hwnd %08x flags %x", ARG(1), ARG(2));
    RET(c, 3, DD_OK);
}

static void DD_SetDisplayMode(X86 *c) {
    mode_w = (int)ARG(1);
    mode_h = (int)ARG(2);
    mode_bpp = (int)ARG(3);
    TRACE("IDirectDraw::SetDisplayMode %dx%d %d bpp", mode_w, mode_h, mode_bpp);
    RET(c, 4, DD_OK);
}

static void DD_RestoreDisplayMode(X86 *c) { RET(c, 1, DD_OK); }

static void DD_GetCaps(X86 *c) {
    uint32_t hw = ARG(1), hel = ARG(2);
    for (int k = 0; k < 2; k++) {
        uint32_t p = k ? hel : hw;
        if (!p) continue;
        uint32_t n = rd32(p);
        if (n < 4 || n > 1024) n = 316;
        memset(M + p, 0, n);
        wr32(p, n);
        wr32(p + 4, 0x40 | 0x400 | 0x200);   /* dwCaps: DDCAPS_BLT, COLORKEY, PALETTE */
        wr32(p + 8, 0x4);                    /* dwCaps2 */
        wr32(p + 12, 0x1);                   /* dwCKeyCaps: DESTBLT */
        wr32(p + 20, 0x4 | 0x400);           /* dwPalCaps: 8BIT, PRIMARYSURFACE */
        wr32(p + 60, 64u << 20);             /* dwVidMemTotal */
        wr32(p + 64, 64u << 20);             /* dwVidMemFree */
    }
    RET(c, 3, DD_OK);
}

static void DD_GetDisplayMode(X86 *c) {
    uint32_t d = ARG(1);
    memset(M + d, 0, SD_BYTES);
    wr32(d + SD_SIZE, SD_BYTES);
    wr32(d + SD_FLAGS, DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT);
    wr32(d + SD_WIDTH, (uint32_t)mode_w);
    wr32(d + SD_HEIGHT, (uint32_t)mode_h);
    wr32(d + SD_PITCH, (uint32_t)(mode_w * mode_bpp / 8));
    write_pf(d + SD_PF, mode_bpp);
    RET(c, 2, DD_OK);
}

static void DD_EnumDisplayModes(X86 *c) {
    uint32_t ctx = ARG(3), cb = ARG(4);
    static const int modes[][3] = { {320, 200, 8}, {320, 240, 8}, {640, 400, 8}, {640, 480, 8},
                                    {640, 480, 16}, {800, 600, 8}, {800, 600, 16} };
    uint32_t d = x86_alloc(SD_BYTES, 16);
    RET(c, 5, DD_OK);
    uint32_t eax = DD_OK;
    for (unsigned k = 0; k < sizeof modes / sizeof modes[0]; k++) {
        memset(M + d, 0, SD_BYTES);
        wr32(d + SD_SIZE, SD_BYTES);
        wr32(d + SD_FLAGS, DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT);
        wr32(d + SD_WIDTH, (uint32_t)modes[k][0]);
        wr32(d + SD_HEIGHT, (uint32_t)modes[k][1]);
        wr32(d + SD_PITCH, (uint32_t)(modes[k][0] * modes[k][2] / 8));
        write_pf(d + SD_PF, modes[k][2]);
        uint32_t a[2] = { d, ctx };
        if (!x86_callback(c, cb, 2, a)) break;
    }
    x86_free(d);
    c->r[EAX] = eax;
}

static void DD_WaitForVerticalBlank(X86 *c) {
    RET(c, 3, DD_OK);
    x86_unlock();
    host_sleep_ns(1000000);
    x86_lock();
}

static void DD_GetVerticalBlankStatus(X86 *c) {
    wr32(ARG(1), (host_ticks_ns() / 1000000ull) % 16 == 0);
    RET(c, 2, DD_OK);
}

static void DD_CreateClipper(X86 *c) { wr32(ARG(2), com_new(vt_clip, 0, NULL)); RET(c, 4, DD_OK); }
static void DD_FlipToGDISurface(X86 *c) { RET(c, 1, DD_OK); }
static void Clip_SetHWnd(X86 *c) { RET(c, 3, DD_OK); }

static void DirectDrawCreate(X86 *c) {
    uint32_t out = ARG(1);
    TRACE("DirectDrawCreate");
    wr32(out, com_new(vt_dd, 0, NULL));
    RET(c, 3, DD_OK);
}

#define M_(n, f) { n, f }
static const ComMethod dd_methods[] = {
    M_("IDirectDraw::QueryInterface", DD_QueryInterface), M_("IDirectDraw::AddRef", com_AddRef),
    M_("IDirectDraw::Release", com_Release), M_("IDirectDraw::Compact", unimpl),
    M_("IDirectDraw::CreateClipper", DD_CreateClipper), M_("IDirectDraw::CreatePalette", DD_CreatePalette),
    M_("IDirectDraw::CreateSurface", DD_CreateSurface), M_("IDirectDraw::DuplicateSurface", unimpl),
    M_("IDirectDraw::EnumDisplayModes", DD_EnumDisplayModes), M_("IDirectDraw::EnumSurfaces", unimpl),
    M_("IDirectDraw::FlipToGDISurface", DD_FlipToGDISurface), M_("IDirectDraw::GetCaps", DD_GetCaps),
    M_("IDirectDraw::GetDisplayMode", DD_GetDisplayMode), M_("IDirectDraw::GetFourCCCodes", unimpl),
    M_("IDirectDraw::GetGDISurface", unimpl), M_("IDirectDraw::GetMonitorFrequency", unimpl),
    M_("IDirectDraw::GetScanLine", unimpl), M_("IDirectDraw::GetVerticalBlankStatus", DD_GetVerticalBlankStatus),
    M_("IDirectDraw::Initialize", unimpl), M_("IDirectDraw::RestoreDisplayMode", DD_RestoreDisplayMode),
    M_("IDirectDraw::SetCooperativeLevel", DD_SetCooperativeLevel),
    M_("IDirectDraw::SetDisplayMode", DD_SetDisplayMode),
    M_("IDirectDraw::WaitForVerticalBlank", DD_WaitForVerticalBlank),
};

static const ComMethod dd2_methods[] = {
    M_("IDirectDraw2::QueryInterface", DD_QueryInterface), M_("IDirectDraw2::AddRef", com_AddRef),
    M_("IDirectDraw2::Release", com_Release), M_("IDirectDraw2::Compact", unimpl),
    M_("IDirectDraw2::CreateClipper", DD_CreateClipper), M_("IDirectDraw2::CreatePalette", DD_CreatePalette),
    M_("IDirectDraw2::CreateSurface", DD_CreateSurface), M_("IDirectDraw2::DuplicateSurface", unimpl),
    M_("IDirectDraw2::EnumDisplayModes", DD_EnumDisplayModes), M_("IDirectDraw2::EnumSurfaces", unimpl),
    M_("IDirectDraw2::FlipToGDISurface", DD_FlipToGDISurface), M_("IDirectDraw2::GetCaps", DD_GetCaps),
    M_("IDirectDraw2::GetDisplayMode", DD_GetDisplayMode), M_("IDirectDraw2::GetFourCCCodes", unimpl),
    M_("IDirectDraw2::GetGDISurface", unimpl), M_("IDirectDraw2::GetMonitorFrequency", unimpl),
    M_("IDirectDraw2::GetScanLine", unimpl), M_("IDirectDraw2::GetVerticalBlankStatus", DD_GetVerticalBlankStatus),
    M_("IDirectDraw2::Initialize", unimpl), M_("IDirectDraw2::RestoreDisplayMode", DD_RestoreDisplayMode),
    M_("IDirectDraw2::SetCooperativeLevel", DD_SetCooperativeLevel),
    M_("IDirectDraw2::SetDisplayMode", DD2_SetDisplayMode),
    M_("IDirectDraw2::WaitForVerticalBlank", DD_WaitForVerticalBlank),
    M_("IDirectDraw2::GetAvailableVidMem", DD2_GetAvailableVidMem),
};

static const ComMethod surf_methods[] = {
    M_("IDirectDrawSurface::QueryInterface", Surf3_QueryInterface), M_("IDirectDrawSurface::AddRef", com_AddRef),
    M_("IDirectDrawSurface::Release", com_Release), M_("IDirectDrawSurface::AddAttachedSurface", unimpl),
    M_("IDirectDrawSurface::AddOverlayDirtyRect", unimpl), M_("IDirectDrawSurface::Blt", Surf_Blt),
    M_("IDirectDrawSurface::BltBatch", unimpl), M_("IDirectDrawSurface::BltFast", Surf_BltFast),
    M_("IDirectDrawSurface::DeleteAttachedSurface", unimpl), M_("IDirectDrawSurface::EnumAttachedSurfaces", unimpl),
    M_("IDirectDrawSurface::EnumOverlayZOrders", unimpl), M_("IDirectDrawSurface::Flip", Surf_Flip),
    M_("IDirectDrawSurface::GetAttachedSurface", Surf_GetAttachedSurface),
    M_("IDirectDrawSurface::GetBltStatus", Surf_GetBltStatus), M_("IDirectDrawSurface::GetCaps", Surf_GetCaps),
    M_("IDirectDrawSurface::GetClipper", unimpl), M_("IDirectDrawSurface::GetColorKey", unimpl),
    M_("IDirectDrawSurface::GetDC", unimpl), M_("IDirectDrawSurface::GetFlipStatus", Surf_GetFlipStatus),
    M_("IDirectDrawSurface::GetOverlayPosition", unimpl), M_("IDirectDrawSurface::GetPalette", Surf_GetPalette),
    M_("IDirectDrawSurface::GetPixelFormat", Surf_GetPixelFormat),
    M_("IDirectDrawSurface::GetSurfaceDesc", Surf_GetSurfaceDesc), M_("IDirectDrawSurface::Initialize", unimpl),
    M_("IDirectDrawSurface::IsLost", Surf_IsLost), M_("IDirectDrawSurface::Lock", Surf_Lock),
    M_("IDirectDrawSurface::ReleaseDC", unimpl), M_("IDirectDrawSurface::Restore", Surf_Restore),
    M_("IDirectDrawSurface::SetClipper", Surf_SetClipper), M_("IDirectDrawSurface::SetColorKey", Surf_SetColorKey),
    M_("IDirectDrawSurface::SetOverlayPosition", unimpl), M_("IDirectDrawSurface::SetPalette", Surf_SetPalette),
    M_("IDirectDrawSurface::Unlock", Surf_Unlock), M_("IDirectDrawSurface::UpdateOverlay", unimpl),
    M_("IDirectDrawSurface::UpdateOverlayDisplay", unimpl), M_("IDirectDrawSurface::UpdateOverlayZOrder", unimpl),
};

static const ComMethod pal_methods[] = {
    M_("IDirectDrawPalette::QueryInterface", Surf_QueryInterface), M_("IDirectDrawPalette::AddRef", com_AddRef),
    M_("IDirectDrawPalette::Release", com_Release), M_("IDirectDrawPalette::GetCaps", Pal_GetCaps),
    M_("IDirectDrawPalette::GetEntries", Pal_GetEntries), M_("IDirectDrawPalette::Initialize", unimpl),
    M_("IDirectDrawPalette::SetEntries", Pal_SetEntries),
};

static const ComMethod clip_methods[] = {
    M_("IDirectDrawClipper::QueryInterface", Surf_QueryInterface), M_("IDirectDrawClipper::AddRef", com_AddRef),
    M_("IDirectDrawClipper::Release", com_Release), M_("IDirectDrawClipper::GetClipList", unimpl),
    M_("IDirectDrawClipper::GetHWnd", unimpl), M_("IDirectDrawClipper::Initialize", unimpl),
    M_("IDirectDrawClipper::IsClipListChanged", unimpl), M_("IDirectDrawClipper::SetClipList", unimpl),
    M_("IDirectDrawClipper::SetHWnd", Clip_SetHWnd),
};

static const Win32Export exports[] = { {"ddraw.dll!DirectDrawCreate", DirectDrawCreate}, {0, 0} };

#define N(a) (int)(sizeof a / sizeof a[0])
void win32_init_ddraw(void) {
    vt_dd = com_vtable(dd_methods, N(dd_methods));
    vt_dd2 = com_vtable(dd2_methods, N(dd2_methods));
    vt_surf = com_vtable(surf_methods, N(surf_methods));
    static ComMethod surf3[N(surf_methods) + 4];     /* IDirectDrawSurface3: + GetDDInterface, PageLock, PageUnlock, SetSurfaceDesc */
    memcpy(surf3, surf_methods, sizeof surf_methods);
    surf3[N(surf_methods)] = (ComMethod)M_("IDirectDrawSurface3::GetDDInterface", unimpl);
    surf3[N(surf_methods) + 1] = (ComMethod)M_("IDirectDrawSurface3::PageLock", unimpl);
    surf3[N(surf_methods) + 2] = (ComMethod)M_("IDirectDrawSurface3::PageUnlock", unimpl);
    surf3[N(surf_methods) + 3] = (ComMethod)M_("IDirectDrawSurface3::SetSurfaceDesc", unimpl);
    vt_surf3 = com_vtable(surf3, N(surf3));
    vt_pal = com_vtable(pal_methods, N(pal_methods));
    vt_clip = com_vtable(clip_methods, N(clip_methods));
    win32_register(exports);
    atexit(dump_surfaces);
}
