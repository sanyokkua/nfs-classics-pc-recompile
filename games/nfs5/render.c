/* SPDX-License-Identifier: MIT
 * NFS Porsche Unleashed: the picture size and shape. The Glide layer draws every frame (menus, movies, races) at a
 * multiple of 480 lines; the game (and voodoo2z.dll) keep their 640 x 480 coordinates. 16:10 and 16:9 widen the
 * framebuffer: 2D (menus, HUD) stays 4:3 in the middle, the race's 3D covers the sides (below). */
#include "win32/win32.h"
#include "host/host.h"
#include "glide/glide.h"
#include "x87.h"
#include "addr.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int scale = 3, shape, trace;          /* shape: C_43, C_1610, C_169 */
enum { C_43, C_1610, C_169 };
static float widen = 1;                       /* the picture's width / its 4:3 width */

static void apply_size(void) {
    int h = 480 * scale, aw = shape == C_43 ? 4 : 16, ah = shape == C_43 ? 3 : shape == C_1610 ? 10 : 9;
    widen = (float)aw / (float)ah * 0.75f;
    glide_set_size((h * aw / ah + 1) & ~1, h);
    glide_set_x_scale(widen);
}

/* A camera's perspective (0x5391b0, thiscall: fov in degrees, aspect, near, far) builds a projection to -1..1 (the
 * matrix at +0x148: x scale cot(fov / 2), y scale cot * aspect; its x focal also at +0xdc) and the view's visibility
 * planes as tan and cos of the half angles (+0xf8, +0xfc horizontal; +0x100, +0x104 vertical). The 4:3 area is all a
 * view can show (the game clips to it), so Hor+ is: the x scale divided by the widening (the same vertical view, a
 * wider horizontal one, squeezed into the 4:3 area), the horizontal plane opened as much, and the Glide layer
 * stretching the perspective vertices back by the widening about the centre into the wider framebuffer. 2D (menus,
 * the HUD: 1/w == 1) is not stretched. */
/* The game's own Graphics > wide screen letterboxes the race (a 640 x 336 view, aspect 1.905, black bars) and puts
 * HUD parts outside the 4:3 area: with the port's 16:10 or 16:9 the bars and a second set of gauges showed at the
 * sides (shot, 2026-12-09). The port's Aspect replaces it: while Aspect is not 4:3 the game's flag (D_WIDE, found by
 * comparing the game's data with the option off and on) is held at 0 from the race's set-up on. At 4:3 the game's letterbox works as it did. */
void nfs5_render_pin(void) {
    if (widen != 1 && rd32(D_WIDE)) wr32(D_WIDE, 0);
}
extern void ORIG(A_RACE_SETUP)(X86 *c);
void HOOK(A_RACE_SETUP)(X86 *c) { nfs5_render_pin(); ORIG(A_RACE_SETUP)(c); }   /* before the race copies the flag */

static float arg_f(X86 *c, int n) { uint32_t v = rd32(c->r[ESP] + 4 + 4 * (uint32_t)n); float f; memcpy(&f, &v, 4); return f; }
extern void ORIG(A_PERSPECTIVE)(X86 *c);
void HOOK(A_PERSPECTIVE)(X86 *c) {
    uint32_t cam = c->r[ECX];
    if (trace) x86_log("[render] perspective cam %08x from %08x fov %g aspect %g near %g far %g\n", cam, rd32(c->r[ESP]), arg_f(c, 0), arg_f(c, 1),
                       arg_f(c, 2), arg_f(c, 3));
    nfs5_render_pin();
    ORIG(A_PERSPECTIVE)(c);
    if (widen != 1) {
        wrf32(cam + 0x148, rdf32(cam + 0x148) / widen);
        wrf32(cam + 0xdc, rdf32(cam + 0xdc) / widen);
        float t = rdf32(cam + 0xf8) * widen;
        wrf32(cam + 0xf8, t);
        wrf32(cam + 0xfc, 1.0f / sqrtf(1 + t * t));
    }
}

static const char *const scale_choices[] = { "1x (640 x 480)", "2x (1280 x 960)", "3x (1920 x 1440)", "4x (2560 x 1920)" };
static const char *const scale_values[] = { "1", "2", "3", "4" };
static const char *const shape_choices[] = { "4:3", "16:10", "16:9" };
static const char *const shape_values[] = { "4:3", "16:10", "16:9" };

static void apply_scale(int choice, int at_start) {
    if (at_start && getenv("NFSPC_SCALE")) return;
    scale = choice < 0 ? 1 : choice > 3 ? 4 : choice + 1;
    apply_size();
}
static void apply_shape(int choice, int at_start) {
    if (at_start && getenv("NFSPC_WIDE")) return;
    shape = choice < 0 || choice > 2 ? C_43 : choice;
    apply_size();
}

void nfs5_render_setup(void) {
    const char *s = getenv("NFSPC_SCALE"), *w = getenv("NFSPC_WIDE");
    if (s) scale = atoi(s) < 1 ? 1 : atoi(s) > 4 ? 4 : atoi(s);
    if (w) shape = atoi(w) == 2 ? C_1610 : atoi(w) ? C_169 : C_43;   /* test hook: 0 4:3, 1 16:9, 2 16:10 */
    trace = getenv("NFSPC_RENDER_TRACE") != NULL;
    apply_size();
    static const OverlayRow rows[] = {
        { .section = OV_GRAPHICS, .group = "Picture", .label = "Resolution Scale",
          .what = "The game is drawn at this multiple of 640 x 480: races, menus and movies.",
          .see = "Sharper cars, track and texts everywhere.",
          .risk = "Costs graphics power.", .choices = scale_choices, .n = 4, .def = 2, .key = PC_VAR("PICTURE_SCALE"),
          .values = scale_values, .apply = apply_scale },
        { .section = OV_GRAPHICS, .group = "Races", .label = "Aspect Ratio",
          .what = "16:10 and 16:9 show more of the road to the sides at the same height. Pick your screen's shape (16:10 for a MacBook) to fill it.",
          .see = "Races; menus, movies and the dashboard stay 4:3 in the middle.",
          .risk = "None. It replaces the game's own Graphics > wide screen (a letterbox), which works only at 4:3.",
          .choices = shape_choices, .n = 3, .def = C_169, .key = PC_VAR("RACE_ASPECT"), .values = shape_values, .apply = apply_shape },
    };
    for (unsigned i = 0; i < sizeof rows / sizeof rows[0]; i++) host_add_row(&rows[i]);
    glide_add_rows();                   /* Anisotropic Filtering, MSAA, Cut-out Edges (engine/pc/glide) */
}
