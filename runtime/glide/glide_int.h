/* SPDX-License-Identifier: GPL-3.0-or-later
 * Glide layer internals shared by glide.c (the API, state, textures, the display list) and glide_raster.c (drawing). */
#pragma once
#include <stdint.h>
#include "glide.h"

/* a vertex in framebuffer pixels; colours 0..255 as Glide gives them */
typedef struct { float x, y, ooz, oow, r, g, b, a, sow, tow; } GVtx;

/* a decoded texture: levels 0 (largest) .. nlev-1, RGBA (R low byte, A high) */
typedef struct GTex {
    int nlev, w[9], h[9];
    uint32_t *lev[9];
    float scale;                 /* level-0 texels per Glide s/t unit (max(w, h) / 256) */
    struct GTex *next;           /* cache chain */
    uint32_t start, end, fmt, small, large, aspect;
    uint64_t pal_id;
    int retired;                 /* replaced (memory overwritten): freed after the frame that may still use it */
    void *gpu;                   /* its GPU copy (glide_vk.cpp), freed with it */
} GTex;

typedef struct {
    /* combine units: function, factor, local, other, invert */
    uint8_t cc_fn, cc_fac, cc_loc, cc_oth, cc_inv;
    uint8_t ac_fn, ac_fac, ac_loc, ac_oth, ac_inv;
    uint8_t tc_fn, tc_fac, tc_afn, tc_afac, tc_inv, tc_ainv;
    uint8_t bl_s, bl_d, bl_as, bl_ad;
    uint8_t at_fn, at_ref;
    uint8_t depth_mode, depth_fn, depth_mask, rgb_mask, a_mask;
    uint8_t cull, chroma, fog_mode;
    uint8_t filt_min, filt_mag, clamp_s, clamp_t, mip_mode;
    int16_t depth_bias;
    uint32_t chroma_rgb;         /* R | G << 8 | B << 16 */
    float fog_rgb[3], konst[4];  /* 0..1 */
    const float *fog_table;      /* 64 entries 0..1 (kept for the frame) */
    GTex *tex;
    int clip[4];                 /* x0 y0 x1 y1 in framebuffer pixels (exclusive end) */
} GState;

enum { OP_TRI, OP_CLEAR, OP_LFB };
typedef struct {
    uint8_t kind;
    uint32_t state;              /* index into the frame's states */
    int bb[4];                   /* bounding box x0 y0 x1 y1 (framebuffer pixels, end exclusive) */
    GVtx v[3];
    /* clear: colour R|G<<8|B<<16|A<<24 and depth; lfb: a rectangle of game pixels (RGBA, A = 0 not written) */
    uint32_t color;
    float depth;
    uint32_t *lfb;
    int lx, ly, lw, lh;
} GOp;

typedef struct {
    GOp *ops;
    unsigned nops, capops;
    GState *states;
    unsigned nstates, capstates;
} GList;

typedef struct {
    int w, h;                    /* framebuffer */
    float sx, sy, ox;            /* game -> framebuffer: X = x * sx + ox, Y = y * sy */
    uint32_t *color;
    float *depth;
} GTarget;

void glide_raster(const GList *l, GTarget *t);

/* A frame handed over for drawing (the worker thread on the CPU, or the GPU on the host's main thread): its display
 * list, the textures to free after it, its fog tables and the framebuffer it is drawn into. */
typedef struct {
    GList l;
    GTex *retired;               /* textures to free after it */
    float fog[256][64];          /* its fog tables */
    int w, h;                    /* the framebuffer */
    float sx, sy, ox;            /* game -> framebuffer */
    int game_w, game_h;
    float gamma;
    uint32_t *readback;          /* GPU: copy the drawn framebuffer here (w x h, RGBA) and signal (grLfbLock) */
    uint64_t probe_ns;           /* NFSPC_LATENCY_PROBE: the key time this picture answers (0: none) */
    uint32_t step;               /* NFSPC_STEP_ADDR: the game's step counter when the picture was made */
} GFrame;

/* the GPU path (glide_vk.cpp; host main thread). glide_gpu_take: the next frame to draw (frees what the frames before
 * the last finished GPU work left), or NULL; glide_gpu_done: it is recorded (its LFB pixels are copied). A readback
 * frame's pixels arrive later: glide_gpu_readback_done once they are in its readback buffer. */
GFrame *glide_gpu_take(void);
void glide_gpu_done(GFrame *f);
void glide_gpu_readback_done(void);
void glide_gpu_tex_free(void *gpu);      /* glide_vk.cpp: a texture's GPU copy (main thread) */
int glide_gpu_start(void);               /* glide_vk.cpp: 1 if the host's GPU takes the frames */
/* the overlay's Glide rows (glide_add_rows): anisotropic taps (1 = off), MSAA samples (1 = off), smooth cut-out edges.
 * The GPU path reads them every frame; the CPU rasterizer ignores them. */
extern volatile int glide_opt_aniso, glide_opt_msaa, glide_opt_smooth;
