/* SPDX-License-Identifier: GPL-3.0-or-later
 * rows_vk: an 8-bit picture drawn on the GPU from a list of pixel rows, for games that fill their polygons themselves.
 *
 * The game side records each row its 3D drawing would write (in drawing order: painter's order, no depth), with the
 * texels the row reads copied into the frame's byte arena. The GPU draws the rows into an 8-bit index picture, then
 * composes it with the game's 2D: an overlay of ow x oh cells (each k x k pixels of the picture), alpha 0 where the
 * picture shows, else the cell's colour; the picture's indices through the palette. The result goes to the host's post
 * passes through the scene hook (host_vk.h, vkr_set_scene). Game-free; used by NFS SE (games/nfs1/render.c).
 *
 * Threads: the game thread takes a frame (rows_gpu_begin), fills it and hands it over (rows_gpu_end); the host's main
 * thread draws the newest one at its next refresh (an older one not drawn yet is dropped, as host_present_rgba does). */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    ROWS_OPAQUE,        /* affine texels: arena[tex + clamp(((v + j dv) >> 16) * stride + ((u + j du) >> 16), 0, lim)] */
    ROWS_KEY,           /* the same, 255 not written */
    ROWS_KEY_SHADE,     /* the same, 255 not written, 254 = shade[destination] */
    ROWS_BYTES,         /* arena[tex + j] */
    ROWS_BYTES_KEY,     /* the same, 255 not written */
    ROWS_FILL,          /* the index u */
    ROWS_SHADE,         /* shade[destination] */
};

typedef struct RowsRow {
    int32_t y, x, n, mode;
    int32_t u, v, du, dv;
    uint32_t tex, stride, lim, pad;
} RowsRow;

typedef struct RowsFrame {
    int w, h;                   /* the picture */
    int k, ow, oh;              /* overlay cells: k x k pixels each, ow x oh of them */
    RowsRow *rows;
    uint32_t nrows, cap_rows;
    uint8_t *arena;
    uint32_t narena, cap_arena;
    uint32_t *breaks;           /* rows that read the destination start a new draw after the earlier rows are written */
    uint32_t nbreaks, cap_breaks;
    uint32_t *overlay;          /* ow x oh, RGBA (R in the low byte), alpha 0: the picture */
    uint32_t cap_overlay;
    uint32_t pal[256];          /* RGBA, as host_present_rgba */
    uint32_t shade[256];
    char shot[256];             /* non-empty: the composed picture is written there (PPM), once drawn */
} RowsFrame;

int rows_gpu_start(void);                       /* 1 when the GPU path is up (a window, Vulkan); call from the game */
RowsFrame *rows_gpu_begin(int w, int h, int k, int ow, int oh);
void rows_gpu_end(RowsFrame *f);                 /* drawn at the next refresh */
void rows_gpu_cancel(RowsFrame *f);              /* not drawn */
RowsRow *rows_gpu_row(RowsFrame *f);            /* one more row (zeroed) */
uint32_t rows_gpu_bytes(RowsFrame *f, const uint8_t *src, uint32_t n);  /* copied into the arena: its offset */
void rows_gpu_break(RowsFrame *f);              /* the next row starts a new draw */

#ifdef __cplusplus
}
#endif
