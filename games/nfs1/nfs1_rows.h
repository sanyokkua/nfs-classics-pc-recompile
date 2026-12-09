/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS SE (PC): one row of pixels as the race's 3D drawing writes it (quads.c builds them from the textured quads; the
 * CPU path writes them, the GPU path (gpu.c) records them for runtime/host/rows_vk). */
#pragma once
#include <stdint.h>
#include "../../runtime/host/rows_vk.h"

enum { ROW_OPAQUE = ROWS_OPAQUE, ROW_KEY = ROWS_KEY, ROW_KEY_SHADE = ROWS_KEY_SHADE };
typedef RowsRow NfsRow;     /* affine rows: tex = the guest address of the texels, stride their row length */

typedef void (*nfs1_row_sink)(const NfsRow *r, void *ctx);
int nfs1_quad_rows(uint32_t shape, uint32_t uvp, uint32_t xyp, int mode, nfs1_row_sink sink, void *ctx);
void nfs1_row_pixels(const NfsRow *r, void *ctx);

/* gpu.c: the GPU path's capture of the 3D pass */
extern int nfs1_capturing;                  /* the 3D pass is recorded (or dropped), not drawn into guest memory */
extern int nfs1_gpu_both;                   /* test: recorded and drawn (gpu.c) */
int nfs1_gpu_here(void);                    /* recording, and the current bitmap is the big picture */
void nfs1_row_gpu(const NfsRow *r, void *ctx);                  /* a quad's affine row */
int nfs1_gpu_bytes(uint32_t dst, const uint8_t *px, int n, int key);   /* a row of literal bytes at a guest address; 0
                                                                          when it is outside the big picture */
void nfs1_gpu_break(void);                  /* rows from here read what the rows before wrote */
int nfs1_gpu_pass_begin(int show, int w, int h, int k, int ow, int pitch, uint32_t base);  /* 1: recording */
void nfs1_gpu_pass_end(void);
RowsFrame *nfs1_gpu_pending(void);          /* the recorded frame, waiting for its 2D */
void nfs1_gpu_submit(void);
void nfs1_gpu_cancel(void);
