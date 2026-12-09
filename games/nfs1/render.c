/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS SE (Windows): the race's 3D picture at k times 640 x 480 (k = 1..4) and in 16:10 or 16:9 (Hor+: the same vertical
 * view, wider sides), with the game's 2D (dashboard, mirror, texts, map) kept at 640 x 480.
 *
 * How the game draws a race frame (0x44cc74; addresses in NFS_WIN.EXE):
 *  - 0x40586c(view, 0) selects the main camera: its camera record (camobj + 0x1c; table 0x4b7080: id, x scale 16.16,
 *    x0, y0, w, h, xoff, yoff, clip w, clip h) gives the projection globals (0x475f68 origin, 0x475fab half size, centre
 *    and focal from the camera's field of view, 0x475e30 the 1/z table). The track is projected (0x44aa94), the mirror is
 *    drawn into its own bitmap with camera 1 and camera 0 is selected again.
 *  - the current bitmap (descriptor at 0x4c78b4: w, h, clip x0 y0 x1 y1, ..., pitch +0x20, row table +0x28 (byte
 *    offsets; they include the shape header), pixels +0x2c, column table +0x30) is the back buffer; 0x43af80 draws sky
 *    and horizon, 0x44b510 the world. Then the dashboard and every other 2D draw follow at 1x.
 * Here (hooks in games/nfs1/hooks.txt): while the main camera is selected its record is a scaled copy (all game code
 * that reads the record, culling and clipping included, sees the big screen) and the projection is set from it; for
 * 16:10 and 16:9 the focal stays the 4:3 one. 0x43af80 starts drawing into a big bitmap of our own (guest memory, own
 * row and column tables); after 0x44b510 the big picture is sampled down into the back buffer (nearest) and the copy kept.
 * The race frame (0x44cc74) is presented once, at its end, and the picture is built then: where the final 640 x 480
 * picture differs from that copy (or lies outside the 3D area) it is the game's 2D, shown from the 1x picture;
 * elsewhere the big 3D picture. Fixed-size parts of the 3D pass are kept at 1x (the arrow over opponents), the polygon
 * fillers whose edge tables hold 600 or 768 rows draw a taller picture in bands, and the horizon tables are moved to
 * bigger guest memory by the lifter (patches in hooks.txt). Nothing here touches the simulation: only the camera
 * globals used for drawing, restored after the world.
 *
 * GPU path (gpu.c, runtime/host/rows_vk; the default with a window): the 3D pass is recorded as rows instead of drawn
 * into the big bitmap, and the back buffer's 3D area gets one colour (the sentinel, the one least used in the last
 * picture), so the 2D drawn over it is found as before; the picture is composed on the GPU from the 1x 2D (an overlay
 * of cells) and the rows. The CPU path stays: the overlay's "Race drawing" CPU, NFSPC_NFS1_CPU=1, or no window.
 *
 * Low-res mode (320 x 200, the game's own option) and menus/movies stay 1x. Settings: NFSPC_SCALE=1..4, NFSPC_WIDE=1
 * (16:9) or 2 (16:10). */
#include <dispatch/dispatch.h>
#include "../../runtime/win32/win32.h"
#include "../../runtime/host/host.h"
#include "nfs1_rows.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void orig_f_0040586c(X86 *c);
void orig_f_00405154(X86 *c);
void orig_f_0043af80(X86 *c);
void orig_f_0044b510(X86 *c);
void orig_f_0044cc74(X86 *c);
void orig_f_00459064(X86 *c);
void f_0040586c(X86 *c);
void f_0043a028(X86 *c);
void f_00475e44(X86 *c);

/* game globals */
enum {
    G_BITMAP = 0x4c78b4,     /* current bitmap descriptor, 14 dwords */
    G_VIEW = 0x511fe0,       /* current view object (camera objects at +0x88 main, +0x8c mirror) */
    G_LOWRES = 0x4b95b4,     /* 1: the 320 x 200 picture */
    G_RESIDX = 0x512018,     /* camera table row: 0 low res, 1 high res */
    G_RCP = 0x4c6220,        /* the 1/z table in use */
    G_ORIGIN_X = 0x4c622c,
    G_HALF_X = 0x4c6224,
    G_CENTRE_X = 0x4c6234, G_CENTRE_Y = 0x4c6238,
    G_FOCAL = 0x4c623c,
    G_SHAKE_X = 0x4f8010, G_SHAKE_Y = 0x4f8014,
    G_CENTRE_SHIFT = 0x4c2d84,
    G_SCREEN_RIGHT = 0x512024,   /* the screen's right edge (640 or 320), set with the mode at 0x44c9a2 */
};
/* guest memory of ours: below the runtime's heaps (0x20000000), above the image. The horizon tables are moved here
 * by the lifter (hooks.txt): 0x18000010 columns, 0x18010000 rows; so is the triangle fillers' table, 0x18050000.
 * (0x10000000.. are module handles.) */
enum {
    MY_RCP = 0x18020000,     /* 1024 dwords */
    MY_RECORD = 0x18021000,  /* the scaled camera record, 10 dwords */
    MY_ROWS = 0x18030000,    /* row table of the big bitmap, up to 4096 rows */
    MY_COLS = 0x18040000,    /* column table of the big bitmap, up to 4096 columns */
    /* 0x18050000: the triangle fillers' texel offset table, 16384 dwords (moved by the lifter, hooks.txt) */
    MY_PIXELS = 0x19000000,  /* the big bitmap, up to 16 MB */
};

static int opt_scale = 1, opt_wide;          /* in use for this frame; wide: 0 4:3, 1 16:9, 2 16:10 (settings.ini) */
static volatile int want_scale = 1, want_wide; /* set by the overlay (main thread) or the environment */

/* this frame's state */
static int in_main;              /* main camera selected with the big record, until the world is drawn */
static uint32_t main_cam, main_record;
static int drawing_big;          /* the big bitmap is the current bitmap */
static uint32_t saved_bitmap[14];
static int k, w1, ox1, wb, hb, pitch_b;   /* scale, layout width at 1x (640/768/854), its left margin, big size */
static int tables_big;           /* the horizon tables are built for the big screen */

/* the last big frame: the back buffer it was sampled into, the sample, the 3D areas */
static int have_frame;
static uint8_t copy1x[640 * 480];
static int r1x0, r1y0, r1x1, r1y1;       /* 3D area at 1x (HUD picture coordinates) */
static int rbx0, rby0, rbx1, rby1;       /* 3D area in the big picture */
static int frame_k, frame_w1, frame_ox1, frame_wb, frame_hb, frame_pitch_b;
enum { COCKPIT_EDGE = 48, COCKPIT_CLIP_H = 360 };   /* the cockpit's 3D area is 306 rows tall */
static int frame_cockpit;          /* wide cockpit view: the interior widened in the picture (compose) */
static uint32_t *out_rgba;

/* the GPU path (gpu.c): this pass is recorded; the frame's 3D is on the GPU; the colour standing for it at 1x */
static int gpu_pass, frame_gpu;
static uint8_t sentinel = 0xfe, next_sentinel = 0xfe;
static int race_show = 1;            /* this race frame is shown (fps60.c draws some only for their timing) */
static volatile int want_gpu = 1;
int nfs1_gpu_wanted(void) {
    static int cpu = -1;
    if (cpu < 0) cpu = getenv("NFSPC_NFS1_CPU") && atoi(getenv("NFSPC_NFS1_CPU")) != 0;
    return !cpu && want_gpu && rows_gpu_start();
}

static const char *wide_name(int w) { return w == 1 ? ", 16:9" : w == 2 ? ", 16:10" : ""; }
static int scaling_wanted(void) { return opt_scale > 1 || opt_wide; }
static int race_hires(void) { return rd32(G_LOWRES) == 0 && rd32(G_RESIDX) == 1; }

/* ---- calling lifted code from a hook: the registers are kept */
typedef struct { uint32_t r[8]; } Regs;
static void save_regs(X86 *c, Regs *s) { memcpy(s->r, c->r, sizeof s->r); }
static void load_regs(X86 *c, const Regs *s) { memcpy(c->r, s->r, sizeof s->r); }
static void call_fn(X86 *c, void (*fn)(X86 *)) {
    push32(c, 0);                 /* return address (the lifted ret pops it) */
    fn(c);
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* the scaled copy of a camera record; full-width records are widened (16:10, 16:9), others keep their 4:3 place */
static int record_widened(uint32_t rec) { return opt_wide && (int)rd32(rec + 0x10) == 640 && rd32(rec + 0x08) == 0; }
static void make_record(uint32_t rec) {
    int32_t v[10];
    for (int i = 0; i < 10; i++) v[i] = (int32_t)rd32(rec + 4 * (uint32_t)i);
    if (record_widened(rec)) {
        v[1] = (int32_t)((int64_t)v[1] * 640 / w1);      /* x scale: pixels per 320-wide unit stay those of 640 */
        v[2] = 0; v[4] = w1 * k; v[6] = v[6] * k; v[8] = v[8] * k + (w1 - 640) * k;
    } else {
        v[2] = (v[2] + ox1) * k; v[4] *= k; v[6] = (v[6] + ox1) * k; v[8] *= k;
    }
    v[3] *= k; v[5] *= k; v[7] *= k; v[9] *= k;
    for (int i = 0; i < 10; i++) wr32(MY_RECORD + 4 * (uint32_t)i, (uint32_t)v[i]);
}

/* horizon tables for a record and a camera (as 0x405154 builds them) */
static void build_horizon(X86 *c, uint32_t cam, uint32_t rec, int fov) {
    Regs s;
    save_regs(c, &s);
    int32_t w = (int32_t)rd32(rec + 0x10);
    int32_t ebx = (int16_t)(((fov << 8) / 360) * 5);
    c->r[EAX] = (uint32_t)w;
    c->r[EDX] = (uint32_t)(fov / 2);
    c->r[EBX] = (uint32_t)ebx;
    c->r[ECX] = (uint32_t)(int32_t)((int64_t)(int32_t)rd32(rec + 4) * w / 320);
    call_fn(c, f_0043a028);
    load_regs(c, &s);
    (void)cam;
}

static void restore_record(void) {
    if (main_cam && rd32(main_cam + 0x1c) == MY_RECORD) wr32(main_cam + 0x1c, main_record);
}

static void set_layout(void) {
    k = opt_scale;
    w1 = opt_wide == 1 ? 854 : opt_wide == 2 ? 768 : 640;
    ox1 = (w1 - 640) / 2;
    wb = w1 * k;
    hb = 480 * k;
    pitch_b = (wb + 3) & ~3;
}

/* 0x40586c(eax = view, edx = 0 main / 1 mirror) */
void f_0040586c(X86 *c) {
    uint32_t view = c->r[EAX];
    int mode = (int)c->r[EDX];
    restore_record();
    if (mode != 0 || !scaling_wanted() || !race_hires()) {
        if (tables_big && mode == 0) {           /* scaling switched off: the horizon tables at 1x again */
            uint32_t cam = rd32(view + 0x88), rec = rd32(cam + 0x1c);
            build_horizon(c, cam, rec, (int)rd32(cam));
            tables_big = 0;
        }
        orig_f_0040586c(c);
        return;
    }
    set_layout();
    Regs s;
    save_regs(c, &s);
    uint32_t cam = rd32(view + 0x88), rec = rd32(cam + 0x1c);
    main_cam = cam;
    main_record = rec;
    int widened = record_widened(rec);
    make_record(rec);
    wr32(cam + 0x1c, MY_RECORD);
    orig_f_0040586c(c);                          /* origin, centre, focal and shake from the scaled record */
    Regs after;
    save_regs(c, &after);
    int fov = (int)rd32(cam);
    if (widened) {                               /* Hor+: the focal of the 4:3 width */
        uint32_t f = rd32(G_FOCAL);
        wr32(G_FOCAL, (uint32_t)(((uint64_t)f * 640 * (uint32_t)k + (uint32_t)wb / 2) / (uint32_t)wb));
    }
    wr32(G_RCP, MY_RCP);
    call_fn(c, f_00475e44);                      /* the 1/z table for this focal */
    int32_t sx = (int32_t)rd32(G_SHAKE_X), sy = (int32_t)rd32(G_SHAKE_Y);
    if ((sx || sy) && rd32(G_CENTRE_SHIFT) == 0) {   /* the camera shake is in 1x pixels */
        wr32(G_CENTRE_X, rd32(G_CENTRE_X) + (uint32_t)(sx * (k - 1)));
        wr32(G_CENTRE_Y, rd32(G_CENTRE_Y) + (uint32_t)(sy * (k - 1)));
    }
    /* the horizon tables for the big screen (with the field of view of the wider picture) */
    int hfov = fov;
    if (widened) hfov = (int)lround(2.0 * atan(tan(fov * M_PI / 360.0) * w1 / 640.0) * 180.0 / M_PI);
    build_horizon(c, cam, MY_RECORD, hfov);
    tables_big = 1;
    load_regs(c, &after);
    (void)s;
    in_main = 1;
    static int logged;
    if (!logged++)
        x86_log("[nfs1] race picture %dx%d (scale %d%s): fov %d, record %dx%d clip %dx%d, focal %u, shift %u\n", wb, hb,
                k, wide_name(opt_wide), fov, (int)rd32(rec + 0x10), (int)rd32(rec + 0x14), (int)rd32(rec + 0x20),
                (int)rd32(rec + 0x24), rd32(G_FOCAL), rd32(G_CENTRE_SHIFT));
}

/* 0x405154(eax = camera object, edx = record index): a view change mid-frame resets the record and projection */
void f_00405154(X86 *c) {
    uint32_t cam = c->r[EAX];
    orig_f_00405154(c);
    if (in_main && cam == main_cam) {
        Regs s;
        save_regs(c, &s);
        c->r[EAX] = rd32(G_VIEW);
        c->r[EDX] = 0;
        call_fn(c, f_0040586c);
        load_regs(c, &s);
    }
}

/* 0x43af80: sky and horizon, the first 3D drawing: from here into the big bitmap */
void f_0043af80(X86 *c) {
    if (!in_main || rd32(main_cam + 0x1c) != MY_RECORD) { orig_f_0043af80(c); return; }
    for (int i = 0; i < 14; i++) saved_bitmap[i] = rd32(G_BITMAP + 4 * (uint32_t)i);
    for (int y = 0; y < hb; y++) wr32(MY_ROWS + 4 * (uint32_t)y, (uint32_t)(y * pitch_b));
    for (int x = 0; x < wb; x++) wr32(MY_COLS + 4 * (uint32_t)x, (uint32_t)x);   /* 8 bpp: byte offset = x */
    int x0 = (int)rd32(MY_RECORD + 0x18), y0 = (int)rd32(MY_RECORD + 0x1c);
    wr32(G_BITMAP + 0x00, (uint32_t)wb);
    wr32(G_BITMAP + 0x04, (uint32_t)hb);
    wr32(G_BITMAP + 0x08, (uint32_t)clampi(x0, 0, wb));
    wr32(G_BITMAP + 0x0c, (uint32_t)clampi(y0, 0, hb));
    wr32(G_BITMAP + 0x10, (uint32_t)clampi(x0 + (int)rd32(MY_RECORD + 0x20), 0, wb));
    wr32(G_BITMAP + 0x14, (uint32_t)clampi(y0 + (int)rd32(MY_RECORD + 0x24), 0, hb));
    wr32(G_BITMAP + 0x20, (uint32_t)pitch_b);
    wr32(G_BITMAP + 0x28, MY_ROWS);
    wr32(G_BITMAP + 0x30, MY_COLS);
    wr32(G_BITMAP + 0x2c, MY_PIXELS);
    wr32(G_BITMAP + 0x34, 0);
    drawing_big = 1;
    gpu_pass = nfs1_gpu_pass_begin(race_show, wb, hb, k, w1, pitch_b, MY_PIXELS);
    /* the sky (0x43b298) drops a quad that lies wholly right of the screen's right edge, a global set with the mode
     * (0x44c9a2: 640): in the big picture it is the big width, for the sky only */
    uint32_t right = rd32(G_SCREEN_RIGHT);
    wr32(G_SCREEN_RIGHT, (uint32_t)wb);
    orig_f_0043af80(c);
    wr32(G_SCREEN_RIGHT, right);
}

/* 0x43b298(eax = the sky object): the sky's panels, a ring of 16 points 22.5 degrees apart (stored twice, 32 entries),
 * drawn as quads from the panel 3 1/8 left of the camera's heading on, [sky + 0x20] = 7 of them: enough for 4:3, but at
 * 16:10 and 16:9 the left screen edge lies past the first panel and a strip of the sky there was not drawn (stale or
 * black; a sliver under the leftmost panel when the camera rolls). hooks.txt starts the window one panel further left
 * (0x43b2b3) and here it is one panel longer, so the right side is the same; at 4:3 the extra panel is off-screen. */
void orig_f_0043b298(X86 *c);
void f_0043b298(X86 *c) {
    uint32_t sky = c->r[EAX], n = rd32(sky + 0x20);
    if (n + 2 <= 16) wr32(sky + 0x20, n + 1);
    orig_f_0043b298(c);
    wr32(sky + 0x20, n);
}

/* 0x44a450(eax = 4 screen points, x at +0, +8, +0x10, +0x18): a scenery quad (billboard, building, tree) is drawn only
 * when every corner's x lies in -0x800..0x800, pixels of the 640-wide picture: 2048 px left of its left edge, 1408 right
 * of its right edge. In the big picture the same fixed limits cut objects whose far corner is off-screen while they are
 * still in view, on the right only (x counts from the left edge): at 2x a corner past 1x x 1024, at 4x past 512, so
 * near roadside objects vanished early on the right. Here the margins are those of the 1x picture, on both sides of
 * the big one. */
void orig_f_0044a450(X86 *c);
void f_0044a450(X86 *c) {
    if (!drawing_big) { orig_f_0044a450(c); return; }
    int32_t lo = -0x800 * k, hi = (0x800 + w1 - 640) * k;
    uint32_t p = c->r[EAX];
    int in = 1;
    for (uint32_t i = 0; i < 4; i++) {
        int32_t x = (int32_t)rd32(p + 8 * i);
        if (x < lo || x > hi) in = 0;
    }
    c->r[EAX] = (uint32_t)in;
    c->r[ESP] += 4;                               /* the return address, as its ret pops it */
}

/* 0x459064(eax = x, edx = y of the tip, ebx = car, ecx = distance): the arrow over an opponent, a triangle of fixed
 * pixel size (9 x 8 at most) drawn with the world. In the big picture it would shrink by k: it is drawn after the
 * sample-down instead, at 1x on the 1x picture, so it keeps its size and look. */
enum { MAX_MARKS = 32 };
static Regs marks[MAX_MARKS];
static int nmarks;
void f_00459064(X86 *c) {
    if (!drawing_big || (k == 1 && !gpu_pass)) { orig_f_00459064(c); return; }   /* GPU: its outline is not recorded */
    if (nmarks < MAX_MARKS) save_regs(c, &marks[nmarks++]);
    c->r[ESP] += 4;                               /* the return address, as its ret pops it */
}
static void replay_marks(X86 *c, int kk, int ox) {
    Regs s;
    save_regs(c, &s);
    for (int i = 0; i < nmarks; i++) {
        Regs r = marks[i];
        r.r[ESP] = s.r[ESP];
        r.r[EAX] = (uint32_t)((int32_t)r.r[EAX] / kk - ox);
        r.r[EDX] = (uint32_t)((int32_t)r.r[EDX] / kk);
        load_regs(c, &r);
        call_fn(c, orig_f_00459064);
    }
    nmarks = 0;
    load_regs(c, &s);
}

/* 0x44b510: the world, the last 3D drawing: sample the big picture into the back buffer, back to 1x */
void f_0044b510(X86 *c) {
    orig_f_0044b510(c);
    if (!drawing_big) return;
    drawing_big = 0;
    if (gpu_pass) nfs1_gpu_pass_end();
    frame_gpu = gpu_pass && nfs1_gpu_pending();
    gpu_pass = 0;
    in_main = 0;
    uint32_t big[14];
    for (int i = 0; i < 14; i++) big[i] = rd32(G_BITMAP + 4 * (uint32_t)i);
    for (int i = 0; i < 14; i++) wr32(G_BITMAP + 4 * (uint32_t)i, saved_bitmap[i]);
    restore_record();
    uint32_t rec = main_record;
    int w = (int)saved_bitmap[0], h = (int)saved_bitmap[1];
    /* the 1x clip as the game set it (0x44cf08) from the real record */
    int cx0 = (int)rd32(rec + 0x18), cy0 = (int)rd32(rec + 0x1c);
    int cx1 = cx0 + (int)rd32(rec + 0x20), cy1 = cy0 + (int)rd32(rec + 0x24);
    wr32(G_BITMAP + 0x08, (uint32_t)clampi(cx0, 0, w));
    wr32(G_BITMAP + 0x0c, (uint32_t)clampi(cy0, 0, h));
    wr32(G_BITMAP + 0x10, (uint32_t)clampi(cx1, 0, w));
    wr32(G_BITMAP + 0x14, (uint32_t)clampi(cy1, 0, h));
    /* the projection back at 1x (the game may project 2D markers after this) */
    Regs s;
    save_regs(c, &s);
    c->r[EAX] = rd32(G_VIEW);
    c->r[EDX] = 0;
    call_fn(c, orig_f_0040586c);
    load_regs(c, &s);
    if (w != 640 || h != 480) { have_frame = 0; nfs1_gpu_cancel(); replay_marks(c, k, ox1); return; }
    /* sample down into the back buffer, keep the copy */
    uint32_t base = saved_bitmap[11], rows = saved_bitmap[10];
    r1x0 = clampi(cx0, 0, 640); r1y0 = clampi(cy0, 0, 480); r1x1 = clampi(cx1, 0, 640); r1y1 = clampi(cy1, 0, 480);
    rbx0 = (int)big[2]; rby0 = (int)big[3]; rbx1 = (int)big[4]; rby1 = (int)big[5];
    const uint8_t *src = M + MY_PIXELS;
    int sample = !frame_gpu || nfs1_gpu_both;
    if (frame_gpu) sentinel = next_sentinel;
    for (int y = r1y0; y < r1y1 && !sample; y++) {   /* GPU: the 3D area at 1x is the sentinel colour */
        uint8_t *d = M + base + rd32(rows + 4 * (uint32_t)y), *cp = copy1x + y * 640;
        memset(d + r1x0, sentinel, (size_t)(r1x1 - r1x0));
        memset(cp + r1x0, sentinel, (size_t)(r1x1 - r1x0));
    }
    for (int y = r1y0; y < r1y1 && sample; y++) {
        const uint8_t *sr = src + (size_t)(y * k) * (size_t)pitch_b;
        uint8_t *d = M + base + rd32(rows + 4 * (uint32_t)y), *cp = copy1x + y * 640;   /* rows hold the header offset */
        for (int x = r1x0; x < r1x1; x++) d[x] = cp[x] = sr[(x + ox1) * k];
    }
    replay_marks(c, k, ox1);
    have_frame = 1;
    frame_k = k; frame_w1 = w1; frame_ox1 = ox1; frame_wb = wb; frame_hb = hb; frame_pitch_b = pitch_b;
    frame_cockpit = w1 != 640 && r1x0 == 0 && r1x1 == 640 && r1y1 - r1y0 < COCKPIT_CLIP_H;   /* the dash takes the bottom of the 1x 3D area */
}

/* test hook NFSPC_TEST_RENDER="s:scale:wide;...": at s seconds after the start the race picture's settings change, at
 * a frame start (the host's NFSPC_TEST_SET is not run headless) */
static uint64_t start_ns;
static void test_render(void) {
    static const char *p = (const char *)1;
    if (p == (const char *)1) p = getenv("NFSPC_TEST_RENDER");
    double t, now = (double)(host_ticks_ns() - start_ns) / 1e9;
    int sc, wd;
    while (p && *p && sscanf(p, "%lf:%d:%d", &t, &sc, &wd) == 3 && now >= t) {
        opt_scale = want_scale = clampi(sc, 1, 4);
        opt_wide = want_wide = wd == 1 || wd == 2 ? wd : 0;
        x86_log("[nfs1] test: race picture scale %d%s at %.2f s\n", opt_scale, wide_name(opt_wide), now);
        p = strchr(p, ';');
        if (p) p++;
    }
}

/* 0x44cc74: one race frame. It locks and unlocks the primary 7 times and may set the palette; it is shown once, at
 * its end (also without scaling: no half-drawn frames, the host's frame rate is the game's). */
int nfs1_fps60_frame(X86 *c);
int nfs1_fps60_picture_ok(void);
unsigned nfs1_polygons;                          /* polygons drawn (fps60.c's check of its pictures) */
/* show: 0 drawn, not shown (fps60.c's hidden step); 1 shown; 2 shown if fps60.c's check passes. Returns: shown. */
int nfs1_race_render(X86 *c, int show) {
    race_show = show != 0;
    ddraw_frame_begin();
    orig_f_0044cc74(c);
    race_show = 1;
    if (show == 2 && !nfs1_fps60_picture_ok()) show = 0;
    if (show) ddraw_frame_end();
    else { ddraw_frame_end_discard(); have_frame = 0; nfs1_gpu_cancel(); }
    return show != 0;
}

void f_0044cc74(X86 *c) {
    opt_scale = want_scale;                      /* settings change between frames, never inside one */
    opt_wide = want_wide;
    test_render();
    if (nfs1_fps60_frame(c)) return;             /* 60 fps (fps60.c) */
    static int profile = -1;
    static uint64_t sum_ns, max_ns;
    static int frames;
    if (profile < 0) profile = getenv("NFSPC_RACE_PROFILE") != NULL;
    uint64_t t0 = profile ? host_ticks_ns() : 0;
    ddraw_frame_begin();
    orig_f_0044cc74(c);
    ddraw_frame_end();
    if (profile) {                               /* test: the race frame's cost (drawing and present) */
        uint64_t dt = host_ticks_ns() - t0;
        sum_ns += dt;
        if (dt > max_ns) max_ns = dt;
        if (++frames == 300) {
            x86_log("[nfs1] race frame: %.2f ms average, %.2f ms max over 300 frames (scale %d%s)\n", sum_ns / 300 / 1e6,
                    max_ns / 1e6, opt_scale, wide_name(opt_wide));
            sum_ns = max_ns = 0;
            frames = 0;
        }
    }
}

/* ---- the picture (ddraw present hook) */
/* 16:10 and 16:9: where each output column u of row v takes the game's 1x 2D from (hx; outside 0..639: none, the race
 * picture at u shows). Every HUD piece keeps its shape; the pieces go to the screen's edges (1x places measured in the
 * game's pictures, the same at every track and in every race):
 *  - the HUD bar (rows 0-31): times (x < 254) to the left edge, lap and position (x >= 404) to the right, speed and gear
 *    in the middle; the gaps take a bar column with no text (403).
 *  - chase and bumper view: the rev counter (x < 170, rows >= 284) to the left edge, the map (x >= 512, rows >= 300) to
 *    the right; where they were, the race picture shows. The band below the 3D area goes on with its own texture.
 *  - cockpit: the interior (pillars, roof, dash) is 2D art 640 wide; below the bar the outer COCKPIT_EDGE columns of each
 *    side are stretched to the screen's edge, the middle (wheel, gauges, mirror) keeps its shape. In the map's rows the
 *    map and the dash right of x 512 go to the right edge unstretched, and only the plain dash between the wheel and the
 *    map (DASH_X0-511) stretches over the gap: the wheel's rim reaches x 489 at most (measured over both locks, every
 *    wheel picture), so it keeps its shape.
 *    Where a stretched column shows the 3D (a window), the 3D is shown at its own place (Hor+). */
enum { BAR_ROWS = 32, BAR_L = 254, BAR_R = 404, BAR_FILL = 403, TACH_X1 = 170, TACH_Y0 = 284, MAP_X0 = 512, MAP_Y0 = 300,
       BAND_TILE = 256, DASH_X0 = 492 };
static int stretch_column(int u, int u0, int u1, int h0, int h1) { return h0 + (u - u0) * (h1 - h0) / (u1 - u0); }
/* the start lights (before the start, in place of the HUD bar): 5 boxes LIGHT_W wide, LIGHT_GAP apart, from x 0 to 639,
 * each with a LIGHT_RIM wide rim. In the wide picture they are 5 equal boxes over the whole width: the rims keep their
 * shape, the inside is stretched, the gaps stay LIGHT_GAP wide. */
enum { LIGHT_W = 120, LIGHT_GAP = 10, LIGHT_RIM = 6, LIGHT_ROW0 = 1, LIGHT_ROW1 = 28 };
static int frame_lights;
static int lights_shown(const uint8_t *px, int pitch) {
    for (int v = LIGHT_ROW0; v <= LIGHT_ROW1; v++) {
        const uint8_t *r = px + v * pitch;
        uint8_t rim = r[0], gap = r[LIGHT_W + LIGHT_GAP / 2];
        if (rim == gap) return 0;
        for (int i = 0; i < 5; i++) {
            int x = i * (LIGHT_W + LIGHT_GAP);
            if (r[x] != rim || r[x + LIGHT_W - 1] != rim) return 0;
            if (i < 4 && (r[x + LIGHT_W] != gap || r[x + LIGHT_W + LIGHT_GAP - 1] != gap)) return 0;
        }
    }
    return 1;
}
static int lights_column(int u) {
    int step = LIGHT_W + LIGHT_GAP, i = u * 5 / (frame_w1 + LIGHT_GAP);
    int s = i * (frame_w1 + LIGHT_GAP) / 5, w = (i + 1) * (frame_w1 + LIGHT_GAP) / 5 - LIGHT_GAP - s, o = u - s, x = i * step;
    if (o >= w) return x + LIGHT_W + (o - w);                      /* the gap */
    if (o < LIGHT_RIM) return x + o;
    if (o >= w - LIGHT_RIM) return x + LIGHT_W - (w - o);
    return stretch_column(o, LIGHT_RIM, w - LIGHT_RIM, x + LIGHT_RIM, x + LIGHT_W - LIGHT_RIM);
}
static int hud_column(int u, int v) {
    int ox = frame_ox1, e = COCKPIT_EDGE, right = u - 2 * ox, h = u - ox;
    if (frame_w1 == 640) return u;
    if (v < BAR_ROWS && frame_lights) return lights_column(u);
    if (v < BAR_ROWS) return u < BAR_L ? u : right >= BAR_R ? right : h >= BAR_L && h < BAR_R ? h : BAR_FILL;
    if (frame_cockpit) {
        if (u < ox + e) return stretch_column(u, 0, ox + e, 0, e);
        if (v >= MAP_Y0) {
            if (right >= MAP_X0) return right;
            if (h >= DASH_X0) return stretch_column(u, ox + DASH_X0, 2 * ox + MAP_X0, DASH_X0, MAP_X0);
            return h;
        }
        if (u >= ox + 640 - e) return stretch_column(u, ox + 640 - e, 2 * ox + 640, 640 - e, 640);
        return h;
    }
    if (v >= TACH_Y0 && u < TACH_X1) return u;
    if (v >= MAP_Y0 && right >= MAP_X0) return right;
    int gone = (v >= TACH_Y0 && h < TACH_X1) || (v >= MAP_Y0 && h >= MAP_X0);
    if (v >= r1y1 && (gone || h < 0 || h >= 640)) return BAND_TILE + (u & 63);   /* below the 3D: the band's texture */
    return gone ? -1 : h;
}
/* rows [v0, v1) of the picture: the game's 1x picture with the race's own k x picture where the race shows through
 * (bands of rows run on several cores: each band writes only its own rows) */
typedef struct { const uint8_t *px; int pitch; const uint32_t *pal; } ComposeJob;
enum { COMPOSE_BANDS = 16 };
static void compose_band(void *ctx, size_t band) {
    const ComposeJob *j = ctx;
    const uint8_t *px = j->px;
    const uint32_t *pal = j->pal;
    int pitch = j->pitch;
    int kk = frame_k, W = frame_wb;
    const uint8_t *big = M + MY_PIXELS;
    int v0 = (int)band * 480 / COMPOSE_BANDS, v1 = (int)(band + 1) * 480 / COMPOSE_BANDS;
    for (int v = v0; v < v1; v++) {
        uint32_t *orow = out_rgba + (size_t)v * kk * W;
        const uint8_t *frow = px + v * pitch, *crow = copy1x + v * 640;
        const uint8_t *brow = big + (size_t)v * kk * frame_pitch_b;
        int vin = v >= r1y0 && v < r1y1;
        for (int u = 0; u < frame_w1; u++) {
            int hx = hud_column(u, v), bx = u * kk;
            int use_big;
            uint32_t col = 0xff000000u;
            if (hx >= 0 && hx < 640) {
                uint8_t i = frow[hx];
                use_big = vin && hx >= r1x0 && hx < r1x1 && i == crow[hx];
                if (!use_big) col = pal[i];
            } else {
                use_big = v * kk >= rby0 && v * kk < rby1 && bx >= rbx0 && bx < rbx1;
            }
            if (use_big) {
                for (int dy = 0; dy < kk; dy++) {
                    const uint8_t *b = brow + (size_t)dy * frame_pitch_b + bx;
                    uint32_t *o = orow + (size_t)dy * W + bx;
                    for (int dx = 0; dx < kk; dx++) o[dx] = pal[b[dx]];
                }
            } else {
                for (int dy = 0; dy < kk; dy++) {
                    uint32_t *o = orow + (size_t)dy * W + bx;
                    for (int dx = 0; dx < kk; dx++) o[dx] = col;
                }
            }
        }
    }
}

/* GPU: the overlay, one cell per 1x pixel: the 2D colour, or alpha 0 where the race picture shows (as compose_band) */
static void overlay_band(void *ctx, size_t band) {
    const ComposeJob *j = ctx;
    RowsFrame *f = nfs1_gpu_pending();
    int v0 = (int)band * 480 / COMPOSE_BANDS, v1 = (int)(band + 1) * 480 / COMPOSE_BANDS;
    for (int v = v0; v < v1; v++) {
        uint32_t *orow = f->overlay + (size_t)v * frame_w1;
        const uint8_t *frow = j->px + v * j->pitch, *crow = copy1x + v * 640;
        int vin = v >= r1y0 && v < r1y1;
        for (int u = 0; u < frame_w1; u++) {
            int hx = hud_column(u, v), bx = u * frame_k;
            uint32_t col = 0xff000000u;
            int use_big;
            if (hx >= 0 && hx < 640) {
                uint8_t i = frow[hx];
                use_big = vin && hx >= r1x0 && hx < r1x1 && i == crow[hx];
                if (!use_big) col = j->pal[i] | 0xff000000u;
            } else {
                use_big = v * frame_k >= rby0 && v * frame_k < rby1 && bx >= rbx0 && bx < rbx1;
            }
            orow[u] = use_big ? 0 : col;
        }
    }
}

/* test NFSPC_NFS1_SHOT=step,step,...:prefix: the picture of the first race frame at or after each simulation step, in
 * prefix_<step>.ppm (both paths) */
static const char *shot_due(void) {
    static const char *spec = (const char *)1, *next;
    static char prefix[200], path[256];
    if (spec == (const char *)1) {
        spec = getenv("NFSPC_NFS1_SHOT");
        const char *colon = spec ? strchr(spec, ':') : NULL;
        if (!colon) spec = NULL;
        else { snprintf(prefix, sizeof prefix, "%s", colon + 1); next = spec; }
    }
    if (!spec || !next || *next == ':') return NULL;
    unsigned step = (unsigned)strtoul(next, NULL, 10), now = rd32(0x4c5590);
    if (now < step || now > step + 1000) return NULL;
    next = strpbrk(next, ",:");
    if (next && *next == ',') next++;
    snprintf(path, sizeof path, "%s_%u.ppm", prefix, step);
    return path;
}

/* test NFSPC_NFS1_SHOTS=lo-hi:prefix: every picture shown while the simulation step is in lo..hi, in
 * prefix_<n>.ppm (n counts the pictures; the step goes to prefix.txt) */
static const char *shots_due(void) {
    static int init; static unsigned lo, hi, n; static char prefix[200], path[256]; static FILE *idx;
    if (!init) {
        init = 1;
        const char *e = getenv("NFSPC_NFS1_SHOTS");
        if (e && sscanf(e, "%u-%u:%199s", &lo, &hi, prefix) == 3) { snprintf(path, sizeof path, "%s.txt", prefix); idx = fopen(path, "w"); }
    }
    unsigned st = rd32(0x4c5590);
    if (!idx || st < lo || st > hi) return NULL;
    fprintf(idx, "%u %u %.3f\n", n, st, host_ticks_ns() / 1e6);
    fflush(idx);
    snprintf(path, sizeof path, "%s_%05u.ppm", prefix, n++);
    return path;
}

static const char *compose_cpu_shot;     /* test: a CPU picture of the same frame (NFSPC_ROWS_CHECK=2) */
static int compose(const uint8_t *px, int pitch, const uint32_t pal[256]) {
    if (!have_frame) return 0;
    have_frame = 0;                             /* one present per race frame (ddraw_frame_begin/end around 0x44cc74) */
    int W = frame_wb, H = frame_hb;
    const char *shot = compose_cpu_shot ? compose_cpu_shot : shot_due();
    if (!shot) shot = shots_due();
    if (shot && getenv("NFSPC_NFS1_SHOT1X")) {   /* test: the game's own 640 x 480 picture (2D and 3D) as well */
        char p1[300];
        snprintf(p1, sizeof p1, "%s.1x.ppm", shot);
        FILE *o = fopen(p1, "wb");
        if (o) {
            fprintf(o, "P6\n640 480\n255\n");
            for (int v = 0; v < 480; v++) for (int u = 0; u < 640; u++) { uint32_t q = pal[px[v * pitch + u]]; fputc(q & 255, o); fputc(q >> 8 & 255, o); fputc(q >> 16 & 255, o); }
            fclose(o);
        }
    }
    compose_cpu_shot = NULL;
    frame_lights = frame_w1 != 640 && lights_shown(px, pitch);
    RowsFrame *f = frame_gpu ? nfs1_gpu_pending() : NULL;
    if (f) {
        ComposeJob job = { px, pitch, pal };
        dispatch_apply_f(COMPOSE_BANDS, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), &job, overlay_band);
        memcpy(f->pal, pal, sizeof f->pal);
        if (shot) snprintf(f->shot, sizeof f->shot, "%s", shot);
        if (nfs1_gpu_both && shot) {                /* test: the CPU's picture of this moment as well */
            static char cpu_shot[300];
            snprintf(cpu_shot, sizeof cpu_shot, "%s.cpu.ppm", shot);
            have_frame = 1;
            frame_gpu = 0;
            nfs1_gpu_both = 0;
            compose_cpu_shot = cpu_shot;
            compose(px, pitch, pal);
            nfs1_gpu_both = 1;
        }
        unsigned hist[256] = { 0 };             /* the next frame's sentinel: the colour least used in this picture */
        for (int v = 0; v < 480; v += 2)
            for (int u = 0; u < 640; u += 2) hist[px[v * pitch + u]]++;
        unsigned best = ~0u;
        for (int i = 1; i < 255; i++)
            if (hist[i] < best) { best = hist[i]; next_sentinel = (uint8_t)i; }
        nfs1_gpu_submit();
        frame_gpu = 0;
        return 1;
    }
    static size_t cap;
    if ((size_t)W * (size_t)H > cap) { cap = (size_t)W * (size_t)H; out_rgba = realloc(out_rgba, cap * 4); }
    ComposeJob job = { px, pitch, pal };
    dispatch_apply_f(COMPOSE_BANDS, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), &job, compose_band);
    if (shot) {
        FILE *o = fopen(shot, "wb");
        if (o) {
            fprintf(o, "P6\n%d %d\n255\n", W, H);
            for (size_t i = 0; i < (size_t)W * H; i++) { uint32_t q = out_rgba[i]; fputc(q & 255, o); fputc(q >> 8 & 255, o); fputc(q >> 16 & 255, o); }
            fclose(o);
        }
    }
    host_present_rgba(out_rgba, W, H, W, frame_w1 == 640 ? 4.0f / 3.0f : frame_w1 == 768 ? 16.0f / 10.0f : 16.0f / 9.0f);
    return 1;
}

/* ---- settings: rows on the overlay's Graphics page (settings.ini), NFSPC_SCALE / NFSPC_WIDE override at start */
static const char *const scale_choices[] = { "1x (640 x 480)", "2x", "3x", "4x" };
static const char *const scale_values[] = { "1", "2", "3", "4" };
static const char *const wide_choices[] = { "4:3", "16:10", "16:9" };
static const char *const wide_values[] = { "0", "2", "1" };
static void apply_scale(int choice, int at_start) {
    if (at_start && getenv("NFSPC_SCALE")) return;
    want_scale = clampi(choice + 1, 1, 4);
}
static void apply_wide(int choice, int at_start) {
    if (at_start && getenv("NFSPC_WIDE")) return;
    want_wide = choice == 1 ? 2 : choice == 2 ? 1 : 0;
}
static const char *const gpu_choices[] = { "GPU", "CPU" };
static const char *const gpu_values[] = { "gpu", "cpu" };
static void apply_gpu(int choice, int at_start) { (void)at_start; want_gpu = choice == 0; }

void nfs1_render_setup(void) {
    start_ns = host_ticks_ns();
    const char *s = getenv("NFSPC_SCALE"), *wd = getenv("NFSPC_WIDE");
    if (s) opt_scale = want_scale = clampi(atoi(s), 1, 4);
    if (wd) opt_wide = want_wide = atoi(wd) == 1 || atoi(wd) == 2 ? atoi(wd) : 0;
    ddraw_present_hook = compose;
    static const OverlayOption rows[] = {
        { .page = "Graphics", .label = "Race resolution",
          .help = "The 3D picture of a race drawn at this multiple of 640 x 480; the dashboard and texts stay as drawn.",
          .where = "Races (high resolution mode); menus and 320 x 200 stay as they are.",
          .choices = scale_choices, .n = 4, .def = 0, .key = "race_scale", .values = scale_values,
          .apply = apply_scale },
        { .page = "Graphics", .label = "Race aspect",
          .help = "16:10 and 16:9 show more to the sides (the same vertical view); pick your screen's shape (16:10 for a "
                  "MacBook) to fill it. In the cockpit the dashboard reaches the edges; texts, gauges and map keep their shape.",
          .where = "Races (high resolution mode); menus and movies stay 4:3.",
          .choices = wide_choices, .n = 3, .def = 0, .key = "race_aspect", .values = wide_values,
          .apply = apply_wide },
        { .page = "Graphics", .label = "Race drawing",
          .help = "GPU draws the race's 3D picture on the graphics card (the same picture, faster at 3x and 4x); CPU draws it as the game does.",
          .where = "Races above 1x 4:3 (high resolution mode); 1x 4:3, menus and 320 x 200 are always drawn as the game does.",
          .choices = gpu_choices, .n = 2, .def = 0, .key = "race_drawing", .values = gpu_values,
          .apply = apply_gpu },
    };
    for (unsigned i = 0; i < sizeof rows / sizeof rows[0]; i++) host_add_option(&rows[i]);
}

/* ---- polygon fillers with edge tables on the stack indexed by the screen row (768 or 600 rows): a taller bitmap is
 * drawn in bands of rows, each with the points' y, the clip rows and the row table moved by the band's first row.
 * Kinds: PTR4 (shape, texture, points[4]), PTRN (a, n, points[n]), INLINE (a, n, x0, y0, x1, y1, ...); all cdecl. */
enum { BAND = 512, G_BM_H = 0x4c78b8, G_CLIP_Y0 = 0x4c78c0, G_CLIP_Y1 = 0x4c78c8, G_ROWTAB = 0x4c78dc };
enum { PTR4, PTRN, INLINE };

static void banded(X86 *c, void (*orig)(X86 *), int kind, int rows) {
    if ((int)rd32(G_BM_H) <= rows) { orig(c); return; }
    Regs entry;
    save_regs(c, &entry);
    uint32_t sp = c->r[ESP];
    uint32_t n = kind == PTR4 ? 4 : rd32(sp + 8);
    uint32_t pts = kind == INLINE ? sp + 12 : rd32(sp + 12);
    if (n > 64) n = 64;
    int32_t y[64], ymin = INT32_MAX, ymax = INT32_MIN;
    for (uint32_t i = 0; i < n; i++) {
        y[i] = (int32_t)rd32(pts + 8 * i + 4);
        if (y[i] < ymin) ymin = y[i];
        if (y[i] > ymax) ymax = y[i];
    }
    int32_t c0 = (int32_t)rd32(G_CLIP_Y0), c1 = (int32_t)rd32(G_CLIP_Y1);
    uint32_t rowtab = rd32(G_ROWTAB);
    int32_t lo = ymin > c0 ? ymin : c0, hi = ymax + 1 < c1 ? ymax + 1 : c1;
    uint32_t eax = entry.r[EAX];
    for (int32_t o = lo < 0 ? 0 : lo / BAND * BAND; o < hi; o += BAND) {
        for (uint32_t i = 0; i < n; i++) wr32(pts + 8 * i + 4, (uint32_t)(y[i] - o));
        wr32(G_CLIP_Y0, (uint32_t)((c0 > o ? c0 : o) - o));
        wr32(G_CLIP_Y1, (uint32_t)((c1 < o + BAND ? c1 : o + BAND) - o));
        wr32(G_ROWTAB, rowtab + 4 * (uint32_t)o);
        load_regs(c, &entry);
        orig(c);
        eax = c->r[EAX];
    }
    for (uint32_t i = 0; i < n; i++) wr32(pts + 8 * i + 4, (uint32_t)y[i]);
    wr32(G_CLIP_Y0, (uint32_t)c0);
    wr32(G_CLIP_Y1, (uint32_t)c1);
    wr32(G_ROWTAB, rowtab);
    load_regs(c, &entry);
    c->r[ESP] += 4;                               /* the return address, as the original ret pops it */
    c->r[EAX] = eax;
}

void orig_f_00486950(X86 *c);
void orig_f_00487180(X86 *c);
void orig_f_004aa600(X86 *c);
void orig_f_0048274c(X86 *c);
void orig_f_0048434e(X86 *c);
void orig_f_00484389(X86 *c);
/* the textured quads: native (quads.c), any height; the game's routine (in bands) for 16-bit pictures or textures */
int nfs1_quad(X86 *c, void (*game)(X86 *), int mode, nfs1_row_sink sink, void *ctx);
static void game_486950(X86 *c) { banded(c, orig_f_00486950, PTR4, 768); }
static void game_487180(X86 *c) { banded(c, orig_f_00487180, PTR4, 768); }
static void game_4aa600(X86 *c) { banded(c, orig_f_004aa600, PTR4, 768); }
static void quad(X86 *c, void (*game)(X86 *), int mode) {
    nfs1_polygons++;
    if (!nfs1_gpu_here()) {
        if (!nfs1_quad(c, game, mode, nfs1_row_pixels, NULL)) game(c);
        return;
    }
    if (mode == ROW_KEY_SHADE) nfs1_gpu_break();     /* colour 254 reads what is under it */
    if (nfs1_gpu_both) {                              /* test: recorded and drawn */
        uint32_t sp = c->r[ESP];
        if (nfs1_quad_rows(rd32(sp + 4), rd32(sp + 8), rd32(sp + 12), mode, nfs1_row_gpu, NULL)) {
            nfs1_quad(c, game, mode, nfs1_row_pixels, NULL);
        } else game(c);
    } else if (!nfs1_quad(c, game, mode, nfs1_row_gpu, NULL)) game(c);
    if (mode == ROW_KEY_SHADE) nfs1_gpu_break();
}
void f_00486950(X86 *c) { quad(c, game_486950, ROW_KEY); }
void f_00487180(X86 *c) { quad(c, game_487180, ROW_OPAQUE); }
void f_004aa600(X86 *c) { quad(c, game_4aa600, ROW_KEY_SHADE); }
void f_0048274c(X86 *c) { nfs1_polygons++; banded(c, orig_f_0048274c, PTRN, 600); }
void f_0048434e(X86 *c) { nfs1_polygons++; banded(c, orig_f_0048434e, PTRN, 600); }
void f_00484389(X86 *c) { nfs1_polygons++; banded(c, orig_f_00484389, INLINE, 600); }
