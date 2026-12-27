/* SPDX-License-Identifier: MIT
 * NFS2 SE: the picture size. The Glide layer draws every frame (menus, movies, races) at a multiple of 480 lines; the
 * game keeps its 640 x 480 coordinates. 16:10 and 16:9 widen the framebuffer (the 2D screens stay 4:3 in the middle). */
#include "win32/win32.h"
#include "host/host.h"
#include "glide/glide.h"
#include "x87.h"

#include <stdlib.h>
#include <string.h>
#include <math.h>

static int scale = 3, wide = 1;     /* wide: 0 4:3, 1 16:9, 2 16:10 (settings.ini values) */

/* 16:9 (or 16:10) in races: the game projects its main view (0, 0, 640 x 480) with the centre moved right by EXT and a clip
 * rectangle EXT wider on each side, so the extra road lands at x 640..640 + 2 EXT (the game's clipping treats any
 * negative x as outside). The Glide layer moves the 3D vertices back by EXT; the 2D HUD stays in the 4:3 middle. The
 * same goes for the integer projection the start lights use (centre at 0x4d8a38). The focal lengths are not touched:
 * the vertical view and the simulation are the same as in 4:3. Screen-fixed models (the start lights) are not shifted. */
static int ar_w(void) { return wide == 1 ? 16 : wide == 2 ? 16 : 4; }
static int ar_h(void) { return wide == 1 ? 9 : wide == 2 ? 10 : 3; }
#define EXT ((480.0f * ar_w() / ar_h() - 640) / 2)   /* 480.0f * 16 / 9: the same float as before 16:10 */
static float arg_f(X86 *c, int n) { uint32_t v = rd32(c->r[ESP] + 4 + 4 * (uint32_t)n); float f; memcpy(&f, &v, 4); return f; }
static int main_view(X86 *c, int x1, int y1) {
    return wide && arg_f(c, 0) == 0 && arg_f(c, 1) == 0 && arg_f(c, x1) == 640 && arg_f(c, y1) == 480;
}

static float bias;                  /* the Glide shift of the current view */

extern void orig_f_00431e20(X86 *c);
void f_00431e20(X86 *c) {           /* projection: x0, y0, fov h, fov v, width, height, flip */
    int m = main_view(c, 4, 5) && rd32(c->r[ESP] + 28) == 0;
    orig_f_00431e20(c);
    if (m) {
        uint32_t v = rd32(0x4d30b8);
        float cx;
        memcpy(&cx, &v, 4);
        wrf32(0x4d30b8, cx + EXT);
        /* the integer projection (start lights and other screen-fixed models): centre = origin + half width */
        wr32(0x4d8a38, rd32(0x4d8a30) + rd32(0x4d8a28) + (uint32_t)lrintf(EXT));
    }
    bias = m ? -EXT : 0;
    glide_set_x_bias(bias);
}

/* the start lights: three shaded spheres at fixed screen places (x 250, 320, 390), drawn with perspective vertices */
extern void orig_f_00479de0(X86 *c);
void f_00479de0(X86 *c) {
    glide_set_x_bias(0);
    orig_f_00479de0(c);
    glide_set_x_bias(bias);
}

extern void orig_f_00431f50(X86 *c);
void f_00431f50(X86 *c) {           /* clip rectangle: x0, y0, x1, y1, near, far */
    if (main_view(c, 2, 3)) wrf32(c->r[ESP] + 12, 640 + 2 * EXT);
    orig_f_00431f50(c);
}

static void apply_size(void) {
    int h = 480 * scale;
    glide_set_size((h * ar_w() / ar_h() + 1) & ~1, h);
}

static const char *const scale_choices[] = { "1x (640 x 480)", "2x (1280 x 960)", "3x (1920 x 1440)", "4x (2560 x 1920)" };
static const char *const scale_values[] = { "1", "2", "3", "4" };
static const char *const wide_choices[] = { "4:3", "16:10", "16:9" };
static const char *const wide_values[] = { "0", "2", "1" };

static void apply_scale(int choice, int at_start) {
    if (at_start && getenv("NFSPC_SCALE")) return;
    scale = choice < 0 ? 1 : choice > 3 ? 4 : choice + 1;
    apply_size();
}
static void apply_wide(int choice, int at_start) {
    if (at_start && getenv("NFSPC_WIDE")) return;
    wide = choice == 1 ? 2 : choice == 2 ? 1 : 0;
    apply_size();
}

void nfs2_render_setup(void) {
    const char *s = getenv("NFSPC_SCALE"), *w = getenv("NFSPC_WIDE");
    if (s) scale = atoi(s) < 1 ? 1 : atoi(s) > 4 ? 4 : atoi(s);
    if (w) wide = atoi(w) == 1 || atoi(w) == 2 ? atoi(w) : 0;
    apply_size();
    static const OverlayRow rows[] = {
        { .section = OV_GRAPHICS, .group = "Picture", .label = "Resolution Scale",
          .what = "The game is drawn at this multiple of 640 x 480: 3D, menus and movies.",
          .see = "Sharper cars, track and texts everywhere.", .risk = "Costs graphics power.",
          .choices = scale_choices, .n = 4, .def = 2, .key = PC_VAR("PICTURE_SCALE"), .values = scale_values, .apply = apply_scale },
        { .section = OV_GRAPHICS, .group = "Races", .label = "Aspect Ratio",
          .what = "16:10 and 16:9 show more of the road to the sides at the same height. Pick your screen's shape (16:10 for a MacBook) to fill it.",
          .see = "Races; menus and movies stay 4:3 in the middle.", .risk = "None; the dashboard keeps its shape.",
          .choices = wide_choices, .n = 3, .def = 2, .key = PC_VAR("PICTURE_ASPECT"), .values = wide_values, .apply = apply_wide },
    };
    host_add_row(&rows[0]);
    glide_add_rows();                   /* Anisotropic Filtering, MSAA, Cut-out Edges: the group "Picture" too */
    host_add_row(&rows[1]);
}
