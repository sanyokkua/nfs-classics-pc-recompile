/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * glide2x.dll (3Dfx Glide 2.x) for Windows 9x games, drawn on the CPU at a higher resolution. Written from the Glide
 * 2.4 SDK documentation (Glide Reference Manual and Programming Guide); OpenGlide and dgVoodoo were read for behaviour
 * notes only, no code is taken from them.
 *
 * The game's calls are recorded per frame into a display list (clears, triangles with their state, lines, points,
 * linear frame buffer writes); at grBufferSwap the list is drawn into a framebuffer of glide_w x glide_h pixels,
 * split into tiles drawn in parallel, and presented. Game coordinates (the window opened by grSstWinOpen, 640 x 480)
 * map to the framebuffer by one scale (glide_h / game height) and a horizontal offset that centres the game's 4:3 area
 * (16:9 framebuffers: wider; a game's own hook makes its 3D cover the sides).
 *
 * Texture memory is the game's own (a byte array of glide_texture_memory, written by grTexDownloadMipMap); a texture is decoded to RGBA
 * when grTexSource selects it (cached by address, format and palette). The pixel pipeline follows the Voodoo order:
 * texture (mipmap level per pixel, point or bilinear), texture combine, chroma key, colour/alpha combine, alpha test,
 * depth test (z or w buffer, bias), fog (table by w or iterated alpha), alpha blend, colour/depth masks. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void glide_init(void);                  /* registers glide2x.dll's exports */
/* the overlay's Glide rows on the Graphics page (Anisotropic Filtering, Anti-Aliasing (MSAA), Cut-out Edges): a game
 * that draws with Glide calls it from game_setup */
void glide_add_rows(void);

/* the framebuffer: set before grSstWinOpen or between frames (applies at the next frame). 0 = the game's size. */
void glide_set_size(int w, int h);
/* the horizontal extent in game pixels that maps to the framebuffer (4:3: 0..640; 16:9 wider) */
void glide_game_extent(float *x0, float *x1);
/* game pixels added to x of perspective vertices (1/w != 1); 2D (1/w == 1) stays. For a 3D view drawn off-centre. */
void glide_set_x_bias(float b);
/* perspective vertices (1/w != 1) stretched horizontally by s about the game's centre (1 = off): a game whose 3D is
 * projected 4:3 with a wider field of view covers a wider framebuffer (one game) */
void glide_set_x_scale(float s);

/* The settings a game draws with (combine, tests, fog, filter, blending), numbers from the log line "not in the game's list" of PC runs. The GPU path
 * makes a pipeline for each before the menu, about four times cheaper a pixel than the general function, which draws every other setting. Set in game_setup. */
typedef struct { uint64_t setting; uint32_t blend; } GlideSetting;
extern const GlideSetting *glide_settings;
extern int glide_settings_count;
extern uint32_t glide_texture_memory;    /* bytes of texture memory the game is told of: 4 MB, a game may set up to 16 MB at its start */
/* while set, grBufferSwap keeps to at most 60 frames a second, as a Voodoo's swap waited for a 60 Hz monitor (a loop
 * that draws as fast as it can, such as menus, or animates per picture, such as a pause camera, runs at its original
 * speed on a 120 Hz screen), and (frames drawn on the GPU) waits until the frame before was taken for the screen
 * (at most 50 ms). */
extern int glide_pace;

#ifdef __cplusplus
}
#endif
