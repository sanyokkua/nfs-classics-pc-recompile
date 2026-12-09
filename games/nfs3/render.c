/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS3: the picture size. The Glide layer draws every frame (menus, movies, races) at a multiple of 480 lines; the
 * game (and VOODOO2A.DLL) keep their 640 x 480 coordinates. 16:9 and 16:10 widen the framebuffer (the 2D screens stay
 * 4:3 in the middle). */
#include "../../runtime/win32/win32.h"
#include "../../runtime/host/host.h"
#include "../../runtime/glide/glide.h"
#include "../../runtime/x86/x87.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int scale = 3, wide, trace;    /* wide: the race picture is widened now */
static void apply_size(void);

/* The game's own Wide Screen option (Options > Graphics and the pause menu's Graphics; kept in the graphics settings
 * block 0x6fbb4c that config.dat saves, the menus edit a copy at 0x662ca0) is the picture's 16:9 switch: the overlay's
 * Aspect row reads and writes the same flag, so the two can never disagree. The game itself letterboxes the race to
 * 640 x 320 when it is on (0x4be5e0: view height = width / 2) and then skips the sky backdrop (0x489240), which left
 * the clear colour (light blue) at the sides of a 16:9 picture. Here the letterbox is replaced by the real 16:9 view
 * below: those two functions run with the flag read as 0. Split screen (0x6fd3b0 == 1) ignores the flag, as the game.
 * The flag stays 0 or 1 (the game's menus know no other value): 1 means "widened", and the width (16:9 or 16:10) is
 * the port's own choice, kept in wide_shape.ini in the save folder. So the game's Wide Screen On gives
 * back the shape last picked in the Aspect row, and Off is 4:3. */
enum { G_WIDE = 0x6fbc4c, G_WIDE_MENU = 0x662da0, G_SPLIT = 0x6fd3b0, G_CONFIG = 0x6fbb40 };
static int wide_env = -1;           /* NFSPC_WIDE: the test hook forces the flag (2: on, at 16:10) */
static int shape_1610;              /* the widened picture is 16:10 (else 16:9) */
static float ext;                   /* the extra width on each side, in the game's 640 x 480 units */
#define EXT ext
/* The picture is widened only while the race loop runs (simtest.c's hook on 0x4c4e40). The front-end screens are 640
 * wide and some keep panels just past x 640 (Race Summary's car stats, slid in by "More..."): on a wide framebuffer
 * they showed in the right bar. A 4:3 framebuffer cuts them at 640, as the game's own screen did. */
extern int nfs3_in_race;
static void sync_wide(void) {
    if (wide_env >= 0) wr32(G_WIDE, (uint32_t)wide_env);
    int w = rd32(G_WIDE) != 0 && nfs3_in_race;
    if (w != wide) { wide = w; apply_size(); }
}
void nfs3_render_race_end(void) { sync_wide(); }
static void flag_off(X86 *c, void (*f)(X86 *)) {
    uint32_t v = rd32(G_WIDE);
    wr32(G_WIDE, 0);
    f(c);
    wr32(G_WIDE, v);
}
/* The game's default graphics settings (0x472d10: first start without config.dat, and its reset) clear the flag; the
 * port's default picture is 16:9, so it is set there. A saved config.dat loads after it and keeps the player's choice. */
extern void orig_f_00472d10(X86 *c);
void f_00472d10(X86 *c) {
    orig_f_00472d10(c);
    wr32(G_WIDE, 1);
    if (trace) fprintf(stderr, "[render] game defaults: Wide Screen on\n");
}
#ifdef NFS3_MODERN_PATCH
/* The Modern Patch rates the machine by the CPU features cpuid reports (0x4f1c70 counts MMX, SSE, SSE2, ... into
 * 0x5652a4, 0..5) and picks the default graphics by it (0x472d10) and a low-end mode at start (0x49616f). The runtime
 * reports a Pentium II without MMX, so the class would be the lowest: lowest detail, the horizon off (0x6fbc2c = 2, no
 * sky). Any Mac is class 5. */
extern void orig_f_004f1c70(X86 *c);
void f_004f1c70(X86 *c) {
    orig_f_004f1c70(c);
    wr32(0x5652a4, 5);
}
/* The patch draws at the resolution its menu or config.dat asks for (0x6fbc18: width, height; class 4 and up defaults
 * to the largest mode); 0x448398 picks the mode from it. The port keeps the game at 640 x 480, as the CD's game: the
 * Resolution row draws it larger, and the 16:9 view above is for 640 x 480 (at 1600 x 1200 the race was smeared). */
extern void orig_f_00448398(X86 *c);
void f_00448398(X86 *c) {
    wr32(0x6fbc18, 480u << 16 | 640u);
    orig_f_00448398(c);
}
#endif
/* The game's own Screen Size row (Options > Graphics) lists the 4:3 modes of the renderer (VOODOO2A.DLL's THRASH table:
 * 640 x 480, 800 x 600, 1024 x 768, ...; the Modern Patch its own list) and the race opens Glide at the one picked: the
 * CD's race setup (0x4a3400) sets it through 0x4bef50, and the views (0x4be5e0) take its size (0x7cdae0). At any size
 * but 640 x 480 the 16:9 view below (made for the game's 640 x 480 units) was never applied, so a wide race showed a
 * 4:3 picture with the clear colour (light blue) at the sides (owner's play-test 2026-12-08: 1024 x 768 picked). The
 * port keeps the game at 640 x 480 and the Resolution row draws it larger, so only 640 x 480 modes enter the list
 * (0x448210, called once per mode by 0x4bed90): the row shows the one size, and a saved larger pick falls back to the
 * first entry (0x4482f0, 0x4483a0). */
extern void orig_f_00448210(X86 *c);
void f_00448210(X86 *c) {           /* add a mode to the Screen Size list */
#ifdef NFS3_MODERN_PATCH
    uint32_t w = rd32(c->r[EDX]), h = rd32(c->r[EDX] + 4), pop = 0;       /* edx -> the mode (width, height, bits) */
#else
    uint32_t w = c->r[EDX], h = c->r[EBX], pop = 4;                       /* edx width, ebx height; ret 4 */
#endif
    if (w != 640 || h != 480) {
        if (trace) x86_log("[render] Screen Size: %u x %u left out\n", w, h);
        c->r[ESP] += 4 + pop;           /* the return address (and argument), as the game's ret pops them */
        return;
    }
    orig_f_00448210(c);
}
extern void orig_f_004be5e0(X86 *c);
void f_004be5e0(X86 *c) {           /* the race views' rectangles (eax: on/off of the game's call, not used) */
    sync_wide();
    flag_off(c, orig_f_004be5e0);
}

/* 16:9 in races (as in NFS2, the same EA engine): the game projects each view with 0x4bf260 and clips with 0x4bf1b0.
 * For the main view (0, 0, 640 x 480) the centre is moved right by EXT and the clip rectangle is EXT wider on each
 * side, so the extra road lands at x 640..640 + 2 EXT (the game's clipping treats any negative x as outside); the Glide
 * layer moves the perspective vertices back by EXT. The focal lengths are not touched: the vertical view and the
 * simulation are the same as in 4:3. The 2D HUD and the mirror (its own view) stay in the 4:3 middle: the shift is on
 * only while the view's 3D part is drawn (0x4bc160); a projection alone does not turn it on (the pause menus set the
 * main view's projection and then draw their panels with perspective vertices). */
static float view_shift;            /* the shift the current projection needs */
static float bias;                  /* the Glide shift now */
static void set_bias(float b) { bias = b; glide_set_x_bias(b); }
static float arg_f(X86 *c, int n) { uint32_t v = rd32(c->r[ESP] + 4 + 4 * (uint32_t)n); float f; memcpy(&f, &v, 4); return f; }

extern void orig_f_004bf260(X86 *c);
void f_004bf260(X86 *c) {           /* projection (stdcall): x0, y0, width, height, fov h, fov v, flip */
    float x0 = arg_f(c, 0), y0 = arg_f(c, 1), w = arg_f(c, 2), h = arg_f(c, 3);
    sync_wide();
    int m = wide && rd32(G_SPLIT) != 1 && x0 == 0 && y0 == 0 && w == 640 && h == 480;
    if (trace) x86_log("[render] projection %g %g %g x %g fov %g %g flip %u%s\n", x0, y0, w, h, arg_f(c, 4), arg_f(c, 5),
                       rd32(c->r[ESP] + 28), m ? " (16:9)" : "");
    orig_f_004bf260(c);
    if (m) wrf32(0x5600a4, rdf32(0x5600a4) + EXT);
    view_shift = m ? -EXT : 0;
}

/* the 3D part of a view (0x4bc160, inside the view's drawing 0x4bc470): the HUD drawn after it has perspective
 * vertices too (not 1/w = 1) and must not be shifted */
extern void orig_f_004bc160(X86 *c);
void f_004bc160(X86 *c) {
    set_bias(view_shift);
    orig_f_004bc160(c);
    set_bias(0);
}

/* 2D drawing inside the view's 3D part, with perspective vertices: never shifted. 0x4c1e20 draws shapes (the HUD,
 * the mirror frame), 0x49bf60 the map's route */
static int unshifted_depth;         /* these calls nest (0x49bf60, 0x4c1e20 and 0x489240 call 0x431900) */
static void unshifted(X86 *c, void (*f)(X86 *)) {
    unshifted_depth++;
    glide_set_x_bias(0);
    f(c);
    /* only the outermost call puts the shift back: an inner one restoring it left the rest of the outer call shifted
     * (the map's route and the in-car dashboard sat EXT left of the 4:3 middle, play-test 2026-12-09) */
    if (--unshifted_depth == 0) glide_set_x_bias(bias);
}
extern void orig_f_004c1e20(X86 *c);
void f_004c1e20(X86 *c) { unshifted(c, orig_f_004c1e20); }
extern void orig_f_0049bf60(X86 *c);
void f_0049bf60(X86 *c) { unshifted(c, orig_f_0049bf60); }
/* 0x431900 draws a 2D menu layer (the pause menus' panel, title bar and buttons, also over a 16:9 race picture whose
 * projection set the shift); its perspective vertices are screen positions too */
extern void orig_f_00431900(X86 *c);
void f_00431900(X86 *c) { unshifted(c, orig_f_00431900); }

/* the in-car dashboard picture (0x489240, in-car camera only): screen-space tiles over the view rectangle (x0, y0, w,
 * h); in 16:9 over a rectangle EXT wider on each side, unshifted, and the rectangle is put back. The Modern Patch keeps
 * its own copy of the main view's rectangle, one pixel larger (0x7a2750, set with the views at 0x4be850: 641 x 481). */
#ifdef NFS3_MODERN_PATCH
#define G_DASH 0x7a2750u
#define G_DASH_W 641u
#else
#define G_DASH 0x7cdb98u
#define G_DASH_W 640u
#endif
/* the tachometer's and speedometer's needles (0x4880b0, called by 0x489240) use one scale for x and y: the rectangle's
 * width / 640 (0x53b69c). Over the widened rectangle they were drawn 1.2x (16:10) or 1.33x (16:9) too long and too low,
 * off their dials (the small gauges' needles, 0x488470, scale x and y apart and were right). They are drawn at the 4:3
 * scale, centred on the stretched dials: the dials' x (0x792040, 0x792068, in 4:3 units from the rectangle's x0) is
 * stretched as the dashboard is, for the call. */
static int dash_e;                  /* while 0x489240 draws over the widened rectangle: EXT, rounded */
extern void orig_f_004880b0(X86 *c);
void f_004880b0(X86 *c) {
    if (!dash_e) { orig_f_004880b0(c); return; }
    uint32_t w = rd32(G_DASH + 8), x1 = rd32(0x792040), x2 = rd32(0x792068);
    float k = (float)w / G_DASH_W;
    wr32(G_DASH + 8, G_DASH_W);
    wr32(0x792040, (uint32_t)(int32_t)lrintf((float)(int32_t)x1 * k));
    wr32(0x792068, (uint32_t)(int32_t)lrintf((float)(int32_t)x2 * k));
    orig_f_004880b0(c);
    wr32(0x792040, x1);
    wr32(0x792068, x2);
    wr32(G_DASH + 8, w);
}
extern void orig_f_00489240(X86 *c);
void f_00489240(X86 *c) {
    if (!wide || rd32(G_DASH) != 0 || rd32(G_DASH + 8) != G_DASH_W) { orig_f_00489240(c); return; }
    uint32_t flag = rd32(G_WIDE);   /* the game skips the backdrop when its Wide Screen is on (the letterbox) */
    wr32(G_WIDE, 0);
    int e = (int)lrintf(EXT);
    wr32(G_DASH, (uint32_t)-e);
    wr32(G_DASH + 8, G_DASH_W + 2u * (uint32_t)e);
    dash_e = e;
    unshifted(c, orig_f_00489240);
    dash_e = 0;
    wr32(G_DASH, 0);
    wr32(G_DASH + 8, G_DASH_W);
    wr32(G_WIDE, flag);
}

extern void orig_f_004bf1b0(X86 *c);
void f_004bf1b0(X86 *c) {           /* clip rectangle (stdcall): x0, y0, x1, y1, near, far */
    if (trace) x86_log("[render] clip %g %g %g %g\n", arg_f(c, 0), arg_f(c, 1), arg_f(c, 2), arg_f(c, 3));
    if (wide && rd32(G_SPLIT) != 1 && arg_f(c, 0) == 0 && arg_f(c, 1) == 0 && arg_f(c, 2) == 640 && arg_f(c, 3) == 480)
        wrf32(c->r[ESP] + 12, 640 + 2 * EXT);
    orig_f_004bf1b0(c);
}

static void apply_size(void) {
    int h = 480 * scale, aw = !wide ? 4 : 16, ah = !wide ? 3 : shape_1610 ? 10 : 9;
    ext = (480.0f * aw / ah - 640) / 2;   /* 16:9: the same float as before 16:10 (480.0f * 16 / 9) */
    glide_set_size((h * aw / ah + 1) & ~1, h);
}

static const char *const scale_choices[] = { "1x (640 x 480)", "2x (1280 x 960)", "3x (1920 x 1440)", "4x (2560 x 1920)" };
static const char *const scale_values[] = { "1", "2", "3", "4" };
static const char *const wide_choices[] = { "4:3", "16:10", "16:9" };
enum { C_43, C_1610, C_169 };

static void apply_scale(int choice, int at_start) {
    if (at_start && getenv("NFSPC_SCALE")) return;
    scale = choice < 0 ? 1 : choice > 3 ? 4 : choice + 1;
    apply_size();
}

/* wide_shape.ini (the save folder): "16:10" or "16:9", the width the game's Wide Screen On means */
static void shape_path(char *path, size_t n) { snprintf(path, n, "%s/wide_shape.ini", win32_save_dir); }
static void shape_load(void) {
    char path[1300], line[16] = "";
    shape_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return;
    if (fgets(line, sizeof line, f)) shape_1610 = strncmp(line, "16:10", 5) == 0;
    fclose(f);
}
static void shape_save(void) {
    char path[1300];
    shape_path(path, sizeof path);
    FILE *f = fopen(path, "w");
    if (!f) return;
    fputs(shape_1610 ? "16:10\n" : "16:9\n", f);
    fclose(f);
}

/* the Aspect row is the game's Wide Screen flag (no settings.ini key) and the widened shape: both menus show and change
 * the same flag */
static int get_wide(void) { return rd32(G_WIDE) == 0 ? C_43 : shape_1610 ? C_1610 : C_169; }
static void set_wide(int choice) {
    int on = choice != C_43;
    if (on && shape_1610 != (choice == C_1610)) {
        shape_1610 = choice == C_1610;
        shape_save();
        if (wide) apply_size();         /* widened now: the new width at once */
    }
    wr32(G_WIDE, (uint32_t)on);
    wr32(G_WIDE_MENU, (uint32_t)on);    /* the game's menu copy, so an open in-game menu does not put it back */
    sync_wide();
    /* and in the game's saved settings: config.dat is the 0x20f0 bytes from 0x6fbb40 (0x472820 writes it after its
     * menus and races; read back at start, no checksum), so the flag is at offset 0x10c. A first run without
     * config.dat gets it at the game's next save. */
    char path[1300];
    snprintf(path, sizeof path, "%s/fedata/config/config.dat", win32_save_dir);
    FILE *f = fopen(path, "r+b");
    if (!f) return;
    uint32_t v = (uint32_t)on;
    if (fseek(f, G_WIDE - G_CONFIG, SEEK_SET) == 0) fwrite(&v, 4, 1, f);
    fclose(f);
}

void nfs3_render_setup(void) {
    const char *s = getenv("NFSPC_SCALE"), *w = getenv("NFSPC_WIDE");
    if (s) scale = atoi(s) < 1 ? 1 : atoi(s) > 4 ? 4 : atoi(s);
    trace = getenv("NFSPC_RENDER_TRACE") != NULL;
    shape_load();
    if (w) { wide_env = atoi(w) != 0; if (wide_env) shape_1610 = atoi(w) == 2; }
    apply_size();
    static const OverlayOption rows[] = {
        { .page = "Graphics", .label = "Resolution",
          .help = "The game is drawn at this multiple of 640 x 480 (3D, menus and movies). The game's own Screen Size is "
                  "fixed at 640 x 480 (a larger one there would undo the wide view); this row sets the real size.",
          .where = "Everywhere.", .choices = scale_choices, .n = 4, .def = 2, .key = "picture_scale",
          .values = scale_values, .apply = apply_scale },
        { .page = "Graphics", .label = "Aspect",
          .help = "The game's own Wide Screen option: 16:10 and 16:9 show more of the road to the sides (the same vertical "
                  "view); menus, the dashboard and the mirror stay 4:3. Pick your screen's shape (16:10 for a MacBook) to "
                  "fill it. The game's Wide Screen On gives back the shape picked here.",
          .where = "Races; menus and movies stay 4:3 in the middle.", .choices = wide_choices, .n = 3, .def = C_169,
          .get = get_wide, .set = set_wide },
    };
    for (unsigned i = 0; i < sizeof rows / sizeof rows[0]; i++) host_add_option(&rows[i]);
    glide_add_rows();                   /* Anisotropic Filtering, MSAA, Cut-out Edges (runtime/glide) */
}
