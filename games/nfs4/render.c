/* SPDX-License-Identifier: MIT
 * NFS4: the picture size. The Glide layer draws every frame (menus, movies, races) at a multiple of 480 lines; the
 * game (and VOODOO2A.DLL) keep their 640 x 480 coordinates. 16:9 and 16:10 widen the framebuffer (the 2D screens
 * stay 4:3 in the middle). The same scheme as NFS3 (games/nfs3/render.c), on NFS4's functions. */
#include "win32/win32.h"
#include "host/host.h"
#include "addr.h"
#include "glide/glide.h"
#include "x87.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int scale = 3, wide, trace;    /* wide: the race picture is widened now */
static void apply_size(void);

/* The game's own Wide Screen option (Options > Graphics, the pause menu's Graphics; kept in the graphics settings
 * block 0x7bd96c that config.dat saves, the menus edit a copy at 0x722708) is the picture's 16:9 switch: the overlay's
 * Aspect row reads and writes the same flag. The game's defaults (0x4c0490, first start without config.dat) turn it
 * on. With it on, the game letterboxes the race to 640 x 320 (0x516090: view height = width / 2; 0x515fd0 opens the
 * letterbox over the race's first 128 steps; 0x5163c0 draws the black bars; 0x516450 zooms the view size) and widens
 * the camera's field of view by 15 degrees (0x534e60). Here those run with the flag read as 0 and the 4:3 view is made
 * 16:9 below (the same vertical view, more road to the sides). Split screen ([0x7be83c] == 1) ignores the flag, as the
 * game does. The flag stays 0 or 1 (the game's menus know no other value): 1 means "widened", and the width (16:9 or
 * 16:10) is the port's own choice, kept in wide_shape.ini in the save folder. So the game's Wide Screen On gives back
 * the shape last picked in the Aspect row, and Off is 4:3. */
enum { G_WIDE = D_WIDE, G_WIDE_MENU = D_GFX_MENU + (D_WIDE - D_GFX), G_CONFIG = D_CONFIG,
       G_CENTRE_X = D_CENTRE_X };
static int wide_env = -1;           /* NFSPC_WIDE: the test hook forces the flag (2: on, at 16:10) */
static int shape_1610;              /* the widened picture is 16:10 (else 16:9) */
static float ext;                   /* the extra width on each side, in the game's 640 x 480 units */
#define EXT ext
static void sync_wide(void) {
    if (wide_env >= 0) wr32(G_WIDE, (uint32_t)wide_env);
    int w = rd32(G_WIDE) != 0;
    if (w != wide) { wide = w; apply_size(); }
}
static void flag_off(X86 *c, void (*f)(X86 *)) {
    sync_wide();
    uint32_t v = rd32(G_WIDE);
    wr32(G_WIDE, 0);
    f(c);
    wr32(G_WIDE, v);
}
extern void ORIG(A_VIEW_RECTS)(X86 *c), ORIG(A_LETTERBOX_OPEN)(X86 *c), ORIG(A_LETTERBOX_BARS)(X86 *c), ORIG(A_VIEW_ZOOM)(X86 *c),
    ORIG(A_CAMERA_FOV)(X86 *c);
void HOOK(A_VIEW_RECTS)(X86 *c) { flag_off(c, ORIG(A_VIEW_RECTS)); }   /* the race views' rectangles */
void HOOK(A_LETTERBOX_OPEN)(X86 *c) { flag_off(c, ORIG(A_LETTERBOX_OPEN)); }   /* the letterbox opening at the race start */
void HOOK(A_LETTERBOX_BARS)(X86 *c) { flag_off(c, ORIG(A_LETTERBOX_BARS)); }   /* the letterbox bars */
void HOOK(A_VIEW_ZOOM)(X86 *c) { flag_off(c, ORIG(A_VIEW_ZOOM)); }   /* the view-size zoom */
void HOOK(A_CAMERA_FOV)(X86 *c) { flag_off(c, ORIG(A_CAMERA_FOV)); }   /* the camera's field of view */

/* 16:9 in races: the game projects a view with 0x453740 and clips with 0x453690. For a full-width view (x 0, 640 x 480;
 * split screen projects each half as 640 x 480 at y -120 / +120 and clips it to 640 x 240) the centre is moved right by EXT and the clip rectangle is EXT wider on each side, so the extra road lands at
 * x 640..640 + 2 EXT (the game's clipping treats any negative x as outside); the Glide layer moves the perspective
 * vertices back by EXT. The focal length is not touched. The shift is on only while a view's 3D part is drawn
 * (0x50dd10); the HUD (0x4cd3e0, drawn inside it) is in screen positions and never shifted. */
static float view_shift;            /* the shift the current projection needs */
static float bias;                  /* the Glide shift now */
static void set_bias(float b) { bias = b; glide_set_x_bias(b); }
static float arg_f(X86 *c, int n) { uint32_t v = rd32(c->r[ESP] + 4 + 4 * (uint32_t)n); float f; memcpy(&f, &v, 4); return f; }
static int full_width(X86 *c) { return wide && arg_f(c, 0) == 0 && arg_f(c, 2) == 640; }

extern void ORIG(A_PROJECTION)(X86 *c);
void HOOK(A_PROJECTION)(X86 *c) {           /* projection (stdcall): x0, y0, width, height, fov h, fov v, flip */
    sync_wide();
    int m = full_width(c) && arg_f(c, 3) == 480;
    if (trace) x86_log("[render] projection %g %g %g x %g fov %g %g flip %u%s\n", arg_f(c, 0), arg_f(c, 1), arg_f(c, 2),
                       arg_f(c, 3), arg_f(c, 4), arg_f(c, 5), rd32(c->r[ESP] + 28), m ? " (16:9)" : "");
    ORIG(A_PROJECTION)(c);
    if (m) wrf32(G_CENTRE_X, rdf32(G_CENTRE_X) + EXT);
    view_shift = m ? -EXT : 0;
}

extern void ORIG(A_CLIP)(X86 *c);
void HOOK(A_CLIP)(X86 *c) {           /* clip rectangle (stdcall): x0, y0, x1, y1, near, far */
    if (trace) x86_log("[render] clip %g %g %g %g\n", arg_f(c, 0), arg_f(c, 1), arg_f(c, 2), arg_f(c, 3));
    if (full_width(c)) wrf32(c->r[ESP] + 12, 640 + 2 * EXT);
    ORIG(A_CLIP)(c);
}

extern void ORIG(A_VIEW_3D)(X86 *c);
void HOOK(A_VIEW_3D)(X86 *c) {           /* the 3D part of a view */
    if (trace) x86_log("[render] 3D part, shift %g\n", view_shift);
    set_bias(view_shift);
    ORIG(A_VIEW_3D)(c);
    set_bias(0);
    if (trace) x86_log("[render] 3D part ends\n");
}

static void unshifted(X86 *c, void (*f)(X86 *)) {
    glide_set_x_bias(0);
    f(c);
    glide_set_x_bias(bias);
}
extern void ORIG(A_HUD)(X86 *c);
/* the HUD (0x4cd3e0, drawn inside the 3D part) is in 4:3 screen positions, and its map is placed through the
 * projection centre: both are drawn unshifted with the 4:3 centre, so the HUD stays in the middle 640 x 480 */
void HOOK(A_HUD)(X86 *c) {
    if (trace) x86_log("[render] HUD\n");
    float shift = view_shift;
    if (shift) wrf32(G_CENTRE_X, rdf32(G_CENTRE_X) + shift);
    unshifted(c, ORIG(A_HUD));
    if (shift) wrf32(G_CENTRE_X, rdf32(G_CENTRE_X) - shift);
}

/* The game's Screen Size (Options > Graphics; greyed on the retail CD, enabled by VEG's Modern Patch) is an index
 * (0x7bd970, kept in config.dat) into the game's list of usable modes (0x721174: the count, then 0x114-byte entries
 * from 0x721178 whose first word is a mode number of VOODOO2A's table: THRASH_about +0x3c the count, +0x40 the table,
 * 40-byte entries from 1: width, height, depth, ..., +0x10 flags, +0x14 colour buffers, +0x18 aux buffers). 0x485d60
 * gives the race's mode number from it; the race opens that mode (0x516f10 -> THRASH_setvideomode) and lays out its
 * views in its size. Every picture of this port is built on 640 x 480 game units (the 16:9 and 16:10 widening, the
 * HUD, the clip) and scaled by the Resolution row: at 1600 x 1200 the race stayed 4:3 with pale side bars (2026-12-08,
 * PORTING-nfs4.md section 3). So the race always gets the 640 x 480 mode of the same depth, and the setting is put
 * back to that entry, so the game's row shows 640 x 480 (and config.dat keeps it). The Resolution row sets the size. */
enum { G_SCREEN = D_GFX + 4, G_SCREEN_MENU = D_GFX_MENU + 4, G_MODES = D_MODE_LIST };
static uint32_t thrash_about(X86 *c) {
    uint32_t regs[8];
    memcpy(regs, c->r, sizeof regs);
    uint32_t a = x86_callback(c, rd32(D_THRASH_ABOUT), 0, NULL);
    memcpy(c->r, regs, sizeof regs);
    return a;
}
static void caps_log(uint32_t about) {          /* NFSPC_THRASH_CAPS=1: the renderer's capability report, once */
    static int done;
    if (done++ || !getenv("NFSPC_THRASH_CAPS")) return;
    char line[600];
    int n = 0;
    for (uint32_t k = 0; k < 0xd0; k += 4) n += snprintf(line + n, sizeof line - (size_t)n, "%s%08x", k % 32 ? " " : k ? "\n  " : "  ", rd32(about + k));
    x86_log("[nfs4] THRASH_about at %08x (0xd0 bytes, words from +0):\n%s\n", about, line);
    uint32_t cnt = rd32(about + 0x3c), tab = rd32(about + 0x40);
    for (uint32_t m = 1; m <= cnt && m < 64; m++) {
        uint32_t e = tab + 40 * m;
        x86_log("[nfs4] THRASH mode %u: %u x %u x %u flags %x buffers %u aux %u\n", m, rd32(e), rd32(e + 4), rd32(e + 8),
                rd32(e + 0x10), rd32(e + 0x14), rd32(e + 0x18));
    }
    uint32_t nl = rd32(G_MODES);
    for (uint32_t i = 0; i < nl && i < 32; i++) x86_log("[nfs4] Screen Size entry %u: mode %u\n", i, rd32(G_MODES + 4 + 0x114 * i));
}
extern void ORIG(A_RACE_MODE)(X86 *c);
void HOOK(A_RACE_MODE)(X86 *c) {                /* returns eax: the race's THRASH mode number */
    uint32_t about = thrash_about(c);
    caps_log(about);
    ORIG(A_RACE_MODE)(c);
    uint32_t cnt = rd32(about + 0x3c), tab = rd32(about + 0x40), m = c->r[EAX];
    if (m < 1 || m > cnt) return;
    uint32_t e = tab + 40 * m;
    if (rd32(e) == 640 && rd32(e + 4) == 480) return;
    uint32_t nl = rd32(G_MODES);
    for (uint32_t i = 0; i < nl && i < 32; i++) {
        uint32_t k = rd32(G_MODES + 4 + 0x114 * i), f = tab + 40 * k;
        if (k < 1 || k > cnt || rd32(f) != 640 || rd32(f + 4) != 480 || rd32(f + 8) != rd32(e + 8)) continue;
        x86_log("[nfs4] the game's Screen Size %u x %u: the race uses 640 x 480 (the Resolution row sets the size)\n",
                rd32(e), rd32(e + 4));
        c->r[EAX] = k;
        wr32(G_SCREEN, i);
        wr32(G_SCREEN_MENU, i);
        return;
    }
}

/* Triple Buffer (Advanced Graphics): the mode search wants 2 + this many colour buffers in a mode, VOODOO2A's modes have
 * 2, so with it on the game finds no mode and quits ("AMF=5 screen.c(563)", at the start or when it is applied). The
 * game's own default is off (its CPU-class defaults set it to 0); it is kept off: the host presents the pictures. */
enum { G_TRIPLE = D_GFX + 0x38 };
extern void ORIG(A_MODE_FIND)(X86 *c);
void HOOK(A_MODE_FIND)(X86 *c) {
    if (rd32(G_TRIPLE)) {
        static int said;
        if (!said++) x86_log("[nfs4] Triple Buffer on: kept off (no video mode has 3 colour buffers; the game would quit)\n");
        wr32(G_TRIPLE, 0);
    }
    ORIG(A_MODE_FIND)(c);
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
    wr32(G_WIDE_MENU, (uint32_t)on);    /* the game's menu copy, so an open game menu does not put it back */
    sync_wide();
    /* and in the game's saved settings: config.dat is the 0x18a4 bytes from 0x7bd854 (written after its menus and
     * races, read back at start), so the flag is at offset 0x158. A first run without config.dat gets it at the game's
     * next save. Retail keeps it under NFS\SaveData, the Modern Patch under SaveData. */
    char path[1300];
    snprintf(path, sizeof path, "%s/NFS/SaveData/config.dat", win32_save_dir);
    FILE *f = fopen(path, "r+b");
    if (!f) {
        snprintf(path, sizeof path, "%s/SaveData/config.dat", win32_save_dir);
        f = fopen(path, "r+b");
    }
    if (!f) return;
    uint32_t v = (uint32_t)on;
    if (fseek(f, G_WIDE - G_CONFIG, SEEK_SET) == 0) fwrite(&v, 4, 1, f);
    fclose(f);
}

/* The game picks a new player's graphics by processor class: features counted with cpuid, which it does not find here
 * (0x565d80), so every Mac was class 0 of 0..4: the lowest details, View Distance Close. Only these settings take class
 * 4's values (tables 0x5b9be0 to 0x5b9c50); the class itself stays, the game reads it in two other places too. */
static const struct { uint8_t at, slow, fast; } details[] = {
    { 0x10, 2, 0 }, { 0x18, 0, 1 }, { 0x1c, 0, 1 }, { 0x20, 3, 1 }, { 0x24, 2, 0 }, { 0x28, 2, 0 }, { 0x30, 0, 1 },
};
enum { DETAILS = sizeof details / sizeof details[0] };
extern void ORIG(A_DEFAULT_GFX)(X86 *c);
void HOOK(A_DEFAULT_GFX)(X86 *c) {
    ORIG(A_DEFAULT_GFX)(c);
    for (int i = 0; i < DETAILS; i++) wr32(D_GFX + details[i].at, details[i].fast);
}

/* Once: a config.dat that still has all of class 0's values was never changed by the player and gets class 4's too. */
static void raise_details(void) {
    char path[1300];
    snprintf(path, sizeof path, "%s/details_raised.txt", win32_save_dir);
    FILE *mark = fopen(path, "r");
    if (mark) { fclose(mark); return; }
    snprintf(path, sizeof path, "%s/SaveData/config.dat", win32_save_dir);
    FILE *f = fopen(path, "r+b");
    if (f) {
        uint32_t gfx[13];
        const long at = D_GFX - G_CONFIG;
        int same = fseek(f, at, SEEK_SET) == 0 && fread(gfx, sizeof gfx, 1, f) == 1;
        for (int i = 0; i < DETAILS; i++) same = same && gfx[details[i].at / 4] == details[i].slow;
        if (same) {
            for (int i = 0; i < DETAILS; i++) gfx[details[i].at / 4] = details[i].fast;
            same = fseek(f, at, SEEK_SET) == 0 && fwrite(gfx, sizeof gfx, 1, f) == 1;
        }
        if (fclose(f) == 0 && same) x86_log("[nfs4] graphics details raised once: they were the slowest processor's\n");
    }
    snprintf(path, sizeof path, "%s/details_raised.txt", win32_save_dir);
    if ((mark = fopen(path, "w"))) { fputs("done\n", mark); fclose(mark); }
}

void nfs4_render_setup(void) {
    raise_details();
    const char *s = getenv("NFSPC_SCALE"), *w = getenv("NFSPC_WIDE");
    if (s) scale = atoi(s) < 1 ? 1 : atoi(s) > 4 ? 4 : atoi(s);
    trace = getenv("NFSPC_RENDER_TRACE") != NULL;
    shape_load();
    if (w) { wide_env = atoi(w) != 0; if (wide_env) shape_1610 = atoi(w) == 2; }
    apply_size();
    static const OverlayRow rows[] = {
        { .section = OV_GRAPHICS, .group = "Picture", .label = "Resolution Scale",
          .what = "The game is drawn at this multiple of 640 x 480: races, menus and movies.",
          .see = "Sharper cars, track and texts everywhere. The game's own Screen Size stays at 640 x 480: this row sets the real size.",
          .risk = "Costs graphics power.", .choices = scale_choices, .n = 4, .def = 2, .key = PC_VAR("PICTURE_SCALE"),
          .values = scale_values, .apply = apply_scale },
        { .section = OV_GRAPHICS, .group = "Races", .label = "Aspect Ratio",
          .what = "The game's own Wide Screen option. 16:10 and 16:9 show more of the road to the sides at the same height. Pick your "
                  "screen's shape (16:10 for a MacBook) to fill it.",
          .see = "Races; menus, movies and the dashboard stay 4:3 in the middle.",
          .risk = "None. The game's Wide Screen On uses the shape last picked here.",
          .choices = wide_choices, .n = 3, .def = C_169, .get = get_wide, .set = set_wide },
    };
    for (unsigned i = 0; i < sizeof rows / sizeof rows[0]; i++) host_add_row(&rows[i]);
    glide_add_rows();                   /* Anisotropic Filtering, MSAA, Cut-out Edges (engine/pc/glide) */
}
