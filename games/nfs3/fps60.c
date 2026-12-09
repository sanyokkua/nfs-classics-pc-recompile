/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS III (Windows): races at 60 or 120 pictures a second, placed by time. The race simulation keeps its fixed step (64 a
 * second, counted in [0x7d3684]); the game draws one picture per step, so on a 60 Hz screen one picture in 16 is lost
 * and on a 120 Hz screen 7 of 8 stay two refreshes and 1 stays one (judder). Here pictures are drawn at the screen's
 * rate, each with the camera and the cars placed between the last two steps.
 *
 * The race loop (0x4c4e40) runs the steps that are due and draws one race picture (0x4bc680). With this on, that
 * picture is drawn as the game does but not shown (glide_hide), and then, until the next step is due, pictures are
 * drawn at the chosen rate with the camera and the cars between the previous step and this one (alpha = time since this
 * step / step length: one step, 15.6 ms, of delay). After each such picture the values are put back, so the simulation
 * never sees them.
 *
 * What is blended (2026-12-09; before, every memory word that moved smoothly was blended on its own, and the camera and
 * a car could be a step apart in one picture: the car jumped or vanished, play-test 2026-12-08): only transforms, all
 * floats, read at the end of each step (0x4c48d0) and blended as floats:
 * - each player's camera object ([0x5e10b8 + 4 p], else [0x5e10b0 + 4 p]; in-car 0x5e0dd8, chase 0x5e02a0): position
 *   +0x14, offset +0x20 (chase), rotation +0x2c (15 floats). Not the view camera 0x5dd950 + 0x60 p (and 0x7a3d1c): each
 *   picture computes it from the camera object (0x4228e0), so a blend written there is overwritten;
 * - each car (0x9ac bytes from 0x5e1120, up to 16; one whose first rotation row is not of length 1 is left alone):
 *   position +0x98, rotation +0xc0, rotation and point +0x124..+0x153, rotation +0x190 and four corner points
 *   +0x1b4..+0x1e3. Some of these change only every other step (the game's 32 Hz parts); they then move as in the game.
 * Everything else (world, particles, the HUD, the cars' discrete state) is the step's own.
 * Cuts: when the camera moved more than 8 units or turned more than about 25 degrees in one step (a camera change,
 * reset, the start), that step is shown as the game draws it. A car that jumped more than 8 units stays at its step.
 * Check: a blended picture with clearly fewer triangles than the picture before (a car or part of the world not drawn)
 * ends blending for that step (that picture was already shown: the check stops the next ones). A step drawn too late is
 * shown as the game draws it; three late steps in 32, or a failed check, show the game's pictures for at least 64 steps
 * (1 s) and until 64 steps in a row were on time (no flipping between the two rates).
 *
 * The steps' clock: the game's timer callback (0x42dc60, 128 a second) counts [0x5efdf8] at 64 a second; the loop's
 * step target ([0x7d36ac]) follows that count. Each count's time is recorded (hook below); step s is due at the count
 * s + off, off the smallest count - step seen at a step's first picture over the last 64 steps (the loop on time).
 *
 * Tests: NFSPC_FPS60=0|1|2 (Original, 60, 120), NFSPC_FPS60_ALPHA=<0..1> (every blended picture at that alpha),
 * NFSPC_FPS60_TRACE=1 (statistics every 300 steps, the first 30 cuts; 3: each picture's time, alpha and triangles; 4: each
 * blended picture's camera and car). NFSPC_FPS60_TEST=k (headless
 * tests): k + 1 pictures per step at alpha 0, 1/k, .., 1 whatever the time (each step's pictures can be checked on their
 * own: they must go smoothly from the step before to this one), each written with NFSPC_FPS60_DUMP=<file> as raw RGB
 * (<file>.txt: step, alpha, triangles, size), and the alpha-1 picture compared with the game's own. */
#include "../../runtime/win32/win32.h"
#include "../../runtime/host/host.h"
#include "../../runtime/glide/glide.h"
#include "../../runtime/x86/x87.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int nfs3_in_race;                 /* simtest.c: inside the race loop */
void orig_f_004bc680(X86 *c);
static void race_render(X86 *c, int show) {
    glide_hide = !show;
    orig_f_004bc680(c);
    glide_hide = 0;
}

enum {
    G_STEP = 0x7d3684,                   /* the race steps done (64 a second) */
    G_C64 = 0x5efdf8,                    /* the timer's 64 Hz count (the steps' clock) */
    CAM_PTR = 0x5e10b0, CAM_PTR2 = 0x5e10b8,   /* -> each player's camera object (the second: one that overrides) */
    CAM_OFF = 0x14, CAM_F = 15,          /* its position, offset (chase) and rotation: 15 floats */
    NCAM = 2,
    CARS = 0x5e1120, CAR_SIZE = 0x9ac, NCAR = 16,
    STEP_NS = 15625000,                  /* 1/64 s */
};
static const struct { uint16_t off, n; } car_runs[] = { { 0x98, 3 }, { 0xc0, 9 }, { 0x124, 12 }, { 0x190, 21 } };
enum { CAR_F = 45, NF = NCAM * CAM_F + NCAR * CAR_F, NHIST = 4 };
static const float CUT_MOVE = 8.0f, CUT_TURN = 0.9f;   /* units in one step; cosine of the turn */

static volatile int want_mode;           /* 0 Original, 1 60 fps, 2 120 fps */
static int fixed_q16 = -1, trace, test_k;
static FILE *dump_f, *dump_txt;

/* the fields at the end of each step: the cameras' (their objects can change) and the cars' */
static uint32_t hist_fa[NHIST][NF], hist[NHIST][NF], hist_step[NHIST] = { ~0u, ~0u, ~0u, ~0u };
static uint32_t fa[NF], saved[NF], wrote[NF];
static uint8_t use[NF];                  /* blended in this step's pictures */

static uint32_t cam_obj(int p) {
    uint32_t o = rd32(CAM_PTR2 + 4u * (uint32_t)p);
    return o ? o : rd32(CAM_PTR + 4u * (uint32_t)p);
}

/* simtest.c's step hook calls this after each race step */
void nfs3_fps60_step(void) {
    if (!want_mode && !test_k) return;
    uint32_t s = rd32(G_STEP), *h = hist[s % NHIST], *a = hist_fa[s % NHIST];
    int k = 0;
    for (int p = 0; p < NCAM; p++) {
        uint32_t o = cam_obj(p);
        int ok = o >= 0x536000 && o < 0x9f0000;   /* in the game's data (the objects are there) */
        for (int i = 0; i < CAM_F; i++, k++) a[k] = ok ? o + CAM_OFF + 4u * (uint32_t)i : 0;
    }
    for (int c = 0; c < NCAR; c++)
        for (unsigned r = 0; r < sizeof car_runs / sizeof car_runs[0]; r++)
            for (int i = 0; i < car_runs[r].n; i++, k++) a[k] = CARS + (uint32_t)c * CAR_SIZE + car_runs[r].off + 4u * (uint32_t)i;
    for (int i = 0; i < NF; i++) h[i] = a[i] ? rd32(a[i]) : 0;
    hist_step[s % NHIST] = s;
}

static float f32(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
static uint32_t u32(float f) { uint32_t v; memcpy(&v, &f, 4); return v; }
static float dist3(const uint32_t *a, const uint32_t *b) {
    float dx = f32(a[0]) - f32(b[0]), dy = f32(a[1]) - f32(b[1]), dz = f32(a[2]) - f32(b[2]);
    return sqrtf(dx * dx + dy * dy + dz * dz);
}
static float dot3(const uint32_t *a, const uint32_t *b) {
    return f32(a[0]) * f32(b[0]) + f32(a[1]) * f32(b[1]) + f32(a[2]) * f32(b[2]);
}
static int unit_row(const uint32_t *r) { float d = dot3(r, r); return d > 0.81f && d < 1.21f; }

/* which fields this step blends: 0 when the step is a cut (show the game's picture). B = step s - 1, C = step s. */
static unsigned cut_cars, live_n;
static int plan_blend(uint32_t s) {
    const uint32_t *B = hist[(s - 1) % NHIST], *C = hist[s % NHIST];
    const uint32_t *FB = hist_fa[(s - 1) % NHIST], *FC = hist_fa[s % NHIST];
    if (hist_step[(s - 1) % NHIST] != s - 1 || hist_step[s % NHIST] != s) return 0;
    memcpy(fa, FC, sizeof fa);
    memset(use, 0, sizeof use);
    for (int p = 0; p < NCAM; p++) {     /* position +0x14, rotation rows from +0x2c */
        int k = p * CAM_F;
        if (!FC[k]) continue;
        if (FB[k] != FC[k] || !unit_row(B + k + 6) || !unit_row(C + k + 6)) return 0;   /* another camera: a cut */
        if (dist3(B + k, C + k) > CUT_MOVE || dot3(B + k + 6, C + k + 6) < CUT_TURN || dot3(B + k + 9, C + k + 9) < CUT_TURN) return 0;
        for (int i = 0; i < CAM_F; i++) use[k + i] = 1;
    }
    for (int c = 0; c < NCAR; c++) {
        int k = NCAM * CAM_F + c * CAR_F;   /* +0x98 position, then +0xc0 rotation */
        if (!unit_row(B + k + 3) || !unit_row(C + k + 3)) continue;
        if (dist3(B + k, C + k) > CUT_MOVE) { cut_cars++; continue; }
        for (int i = 0; i < CAR_F; i++) use[k + i] = 1;
    }
    for (int i = 0; i < NF; i++) {
        if (!use[i]) continue;
        if (!isfinite(f32(B[i])) || !isfinite(f32(C[i]))) use[i] = 0;
        else if (rd32(fa[i]) != C[i]) { use[i] = 0; live_n++; }   /* changed after the step (counted) */
    }
    return 1;
}

static void write_blend(uint32_t s, int q16) {
    const uint32_t *B = hist[(s - 1) % NHIST], *C = hist[s % NHIST];
    const float a = (float)q16 / 65536.0f;
    for (int i = 0; i < NF; i++) {
        if (!use[i]) continue;
        saved[i] = rd32(fa[i]);
        const float b = f32(B[i]), c = f32(C[i]);
        wrote[i] = q16 >= 65536 ? C[i] : u32(b + (c - b) * a);
        wr32(fa[i], wrote[i]);
    }
}
/* back to the step's values; a field the drawing changed meanwhile keeps the drawing's value */
static void undo_blend(void) {
    for (int i = 0; i < NF; i++)
        if (use[i] && rd32(fa[i]) == wrote[i]) wr32(fa[i], saved[i]);
}

static int valid;
static uint32_t last_step;
static uint64_t step_t;                  /* when this step became due, smoothed (below) */
static uint64_t raw_t;                   /* when this step's count was reached (the timer hook) */
static uint64_t tick_ns = STEP_NS;       /* the ticks' measured length (average) */
static uint64_t next_t;
static double tick_ns_ms(void) { return tick_ns / 1e6; }
static uint64_t hid_sum, hid_max, hid_min = ~0ull, late_sum;
static unsigned fallbacks, restarts, cuts, tri_fails;
static unsigned step_tris;               /* triangles of the step's own picture (statistics) */
static unsigned last_tris;               /* triangles of the last picture shown */
static unsigned min_tri_pct = 1000;      /* the smallest ratio of a blended picture's triangles to the picture before */

static void dump_picture(uint32_t s, int q16) {
    if (!dump_f) return;
    int w, h;
    const uint32_t *px = glide_frame(&w, &h);
    if (!px || w <= 0 || h <= 0) return;
    static uint8_t *row;
    static int roww;
    if (roww < w) { row = realloc(row, (size_t)w * 3); roww = w; }
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) { uint32_t v = px[(size_t)y * w + x]; row[3 * x] = (uint8_t)v; row[3 * x + 1] = (uint8_t)(v >> 8); row[3 * x + 2] = (uint8_t)(v >> 16); }
        fwrite(row, 3, (size_t)w, dump_f);
    }
    fprintf(dump_txt, "%u %.4f %u %dx%d %u\n", s, q16 / 65536.0, glide_stats.tris, w, h, step_tris);
}

/* one blended picture; the blended values are put back afterwards. Returns 0 when it failed the check. */
static uint32_t entry_regs[8];          /* the frame function's arguments (Watcom passes them in registers) */
static int blended_picture(X86 *c, uint32_t s, int q16) {
    x86_hold_callbacks_begin();          /* the sound mixer must not see blended values */
    x86_hold_threads = 1;                /* nor the game's other threads */
    write_blend(s, q16);
    uint32_t regs[8];
    memcpy(regs, c->r, sizeof regs);
    memcpy(c->r, entry_regs, sizeof regs);   /* as at the game's call (its return address is still on the stack) */
    if (trace == 4) x86_log("[fps60] step %u alpha %.2f: camera %.3f %.3f %.3f view %.3f %.3f car %.3f %.3f\n", s, q16 / 65536.0,
                            rdf32(fa[0]), rdf32(fa[1]), rdf32(fa[2]), rdf32(0x5dd950), rdf32(0x5dd958), rdf32(CARS + 0x98), rdf32(CARS + 0xa0));
    race_render(c, 1);
    if (trace == 4) x86_log("[fps60]   after: view %.3f %.3f\n", rdf32(0x5dd950), rdf32(0x5dd958));
    memcpy(c->r, regs, sizeof regs);
    undo_blend();
    x86_hold_threads = 0;
    x86_hold_callbacks = 0;
    const unsigned t = glide_stats.tris, prev = last_tris;
    last_tris = t;
    if (prev) { unsigned pct = (unsigned)(1000ull * t / prev); if (pct < min_tri_pct) min_tri_pct = pct; }
    dump_picture(s, q16);
    /* a car is a few hundred triangles of about 2000-4000, and from one picture to the next (a quarter step apart) the
     * count changed by at most 5 % in the test races: 15 % and 200 fewer than the picture before is a part not drawn.
     * (Not against the step's own picture: the game's first drawing of a step adds one-off triangles, up to 800.) */
    if (prev && t * 100 < prev * 85 && prev - t > 200) { tri_fails++; return 0; }
    return 1;
}

static void stats(int pictures) {
    if (!trace) return;
    static uint64_t n, sum_pic;
    n++; sum_pic += (uint64_t)pictures;
    if (n == 300) {
        x86_log("[nfs3] 60 fps: %.2f pictures a step, the game's picture %.2f ms (%.2f-%.2f), %u steps without (%u restarts, %u cuts, %u triangle checks failed), %.2f ms late, ticks %.2f ms, %u cars cut, %u live fields, smallest triangle ratio %.3f\n",
                sum_pic / 300.0, hid_sum / 300e6, hid_min / 1e6, hid_max / 1e6, fallbacks, restarts, cuts, tri_fails, late_sum / 300e6, tick_ns_ms(), cut_cars, live_n, min_tri_pct / 1000.0);
        n = sum_pic = 0; fallbacks = restarts = cuts = tri_fails = cut_cars = live_n = 0; late_sum = 0; hid_sum = hid_max = 0; hid_min = ~0ull; min_tri_pct = 1000;
    }
}

/* the 64 Hz count's times (index value & 63), set by the timer callback's hook */
static uint64_t c64_ns[64];
static uint32_t c64_at[64] = { 1 };
extern void orig_f_0042dc60(X86 *c);
void f_0042dc60(X86 *c) {                /* the game's timer callback (128 a second) */
    uint32_t v = rd32(G_C64);
    orig_f_0042dc60(c);
    uint32_t w = rd32(G_C64);
    if (w != v) { c64_at[w & 63] = w; c64_ns[w & 63] = host_ticks_ns(); }
}
static int32_t c64_off;                  /* step s is due at the count s + c64_off */
static int32_t off_min[64];              /* count - step at each step's first picture (the last 64 steps) */
static int due_count(uint32_t s) { return (int32_t)(rd32(G_C64) - s) >= c64_off; }

/* blended pictures at the chosen rate until the next step is due (the tick reaches s + 1); one that is under way then
 * delays the step by its own length (about 2 ms), which changes nothing in the simulation */
static int blending;                     /* this step's pictures are blended (else the game's own is shown) */
static int step_pics;                    /* blended pictures of this step (statistics) */
static uint32_t post_regs[8];            /* the registers after the game's own picture of this step */
static uint32_t hold_until, on_time_run = 64;   /* hysteresis: after a fallback, the game's pictures until both pass */
static uint32_t late_bits;               /* the last 32 steps: 1 = drawn late */

static void fallback(uint32_t s) {
    hold_until = s + 64;
    on_time_run = 0;
    late_bits = 0;
}

static void pictures(X86 *c, int mode, uint32_t s) {
    const uint64_t period = mode == 2 ? 1000000000ull / 120 : 1000000000ull / 60;
    if (next_t + period < host_ticks_ns()) next_t = host_ticks_ns();
    int n = 0;
    while (blending && !due_count(s + 1)) {
        uint64_t now = host_ticks_ns();
        if (next_t > now) { win32_unlocked_sleep_ns(next_t - now < 1000000 ? next_t - now : 1000000); continue; }
        int64_t since = (int64_t)(now - step_t);
        int64_t q16 = since < 0 ? 0 : since * 65536 / (int64_t)tick_ns;
        if (q16 > 65536) q16 = 65536;
        if (fixed_q16 >= 0) q16 = fixed_q16;
        if (!blended_picture(c, s, (int)q16)) { blending = 0; fallback(s); }
        if (trace == 3) x86_log("[fps60] picture at %.3f ms, step %u, alpha %.3f, %u triangles (own %u)\n", now / 1e6, s, q16 / 65536.0, glide_stats.tris, step_tris);
        memcpy(c->r, post_regs, sizeof post_regs);
        next_t += period;
        n++;
    }
    step_pics += n;
}

/* NFSPC_FPS60_TEST=k: k + 1 pictures at alpha 0, 1/k, .. 1; the alpha-1 picture is compared with the game's own, and
 * so is the game's picture drawn once more with nothing changed (the control: the drawing itself varies a little) */
static uint32_t *own_px;
static size_t own_n;
static unsigned test_pics, test_steps;
static double diff_alpha1, diff_control;      /* sums of the share of pixels that differ by more than 24 */
static double frame_diff(const uint32_t *a, size_t n) {
    int w, h;
    const uint32_t *b = glide_frame(&w, &h);
    if (!b || (size_t)w * (size_t)h != n) return 1;
    size_t d = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t x = a[i], y = b[i];
        for (int k = 0; k < 24; k += 8) { int e = (int)((x >> k) & 255) - (int)((y >> k) & 255); if (e > 24 || e < -24) { d++; break; } }
    }
    return (double)d / (double)n;
}
static void test_pictures(X86 *c, uint32_t s) {
    int w, h;
    const uint32_t *px = glide_frame(&w, &h);
    size_t n = px && w > 0 && h > 0 ? (size_t)w * (size_t)h : 0;
    if (n > own_n) { own_px = realloc(own_px, n * 4); own_n = n; }
    if (n) memcpy(own_px, px, n * 4);
    for (int i = 0; i <= test_k; i++) {
        blended_picture(c, s, (int)(65536ll * i / test_k));
        memcpy(c->r, post_regs, sizeof post_regs);
        test_pics++;
    }
    if (!n) return;
    diff_alpha1 += frame_diff(own_px, n);
    memcpy(c->r, entry_regs, sizeof entry_regs);
    race_render(c, 0);                   /* the control */
    memcpy(c->r, post_regs, sizeof post_regs);
    diff_control += frame_diff(own_px, n);
    test_steps++;
}

/* The race loop draws a picture each time round when no step is due, so a step's first call draws the game's own
 * picture (hidden) and the blended pictures, and the calls after it for the same step draw blended pictures until the
 * next step is due (no more pictures of the game's own; the car log shows the simulation does not depend on how many
 * pictures are drawn). */
static int fps60_frame(X86 *c) {
    int mode = want_mode;
    if (!mode && !test_k) { valid = 0; return 0; }
    uint64_t t0 = host_ticks_ns();
    uint32_t s = rd32(G_STEP);
    if (valid && s == last_step) {                    /* the same step again */
        if (test_k) { c->r[ESP] += 4; return 1; }     /* tests: the step's pictures are drawn */
        if (!blending) return 0;
        /* the race stands (the pause menu, a load): the step does not move for more than 2 step lengths. The game then
         * draws its own pictures (the pause menu is drawn by them), as at Original; blending starts again with the next
         * step that is on time */
        if (t0 - step_t > 2 * tick_ns) {
            blending = 0;
            if (trace) x86_log("[fps60] step %u stands (pause): the game's pictures\n", s);
            return 0;
        }
        memcpy(entry_regs, c->r, sizeof entry_regs);
        pictures(c, mode, s);
        /* the next step is due but the loop's target ([0x7d36ac]) waits for the input thread's tick: let that thread
         * have the lock, else the loop spins here and the next picture comes up to 8 ms late */
        if (due_count(s + 1)) win32_unlocked_sleep_ns(250000);
        memcpy(c->r, entry_regs, sizeof entry_regs);
        c->r[ESP] += 4;                               /* as the game's function returns */
        return 1;
    }
    if (valid && blending) stats(step_pics);
    step_pics = 0;
    int consecutive = valid && s == last_step + 1;
    /* the steps' clock: when the count of this step was reached (else now) */
    int32_t d = (int32_t)(rd32(G_C64) - s);
    if (!consecutive) for (int i = 0; i < 64; i++) off_min[i] = d;
    off_min[s & 63] = d;
    c64_off = off_min[0];
    for (int i = 1; i < 64; i++) if (off_min[i] < c64_off) c64_off = off_min[i];
    uint32_t cs = s + (uint32_t)c64_off;
    uint64_t due = c64_at[cs & 63] == cs ? c64_ns[cs & 63] : t0;
    if (consecutive && due > raw_t && due - raw_t < 2 * STEP_NS) tick_ns = (tick_ns * 15 + (due - raw_t)) / 16;
    raw_t = due;
    /* the timer callback that counts is re-armed every 7-10 ms, so the counts come up to 4 ms early or late: the step's
     * time is predicted (the last one + the measured length) and moved an eighth of the way to the count's time, else
     * the blended pictures' positions jitter by that much (measured: a picture advanced 0.56 to 1.66 steps at 60 fps) */
    uint64_t pred = step_t + tick_ns;
    int64_t err = (int64_t)(due - pred);
    step_t = consecutive && err < 2 * (int64_t)tick_ns && -err < 2 * (int64_t)tick_ns ? pred + err / 8 : due;
    last_step = s;
    valid = 1;
    late_sum += t0 > step_t ? t0 - step_t : 0; restarts += !consecutive;
    /* blended pictures only when this step is drawn in the first half of its time (else it is shown as the game draws
     * it), the step is not a cut, and no fallback is holding */
    const int on_time = test_k || (consecutive && (int64_t)(t0 - step_t) < (int64_t)tick_ns / 2);
    late_bits = late_bits << 1 | !on_time;
    if (__builtin_popcount(late_bits) >= 3) fallback(s);   /* the machine does not keep up: hold (one late step: that one) */
    else if (on_time && on_time_run < 64) on_time_run++;
    const int planned = plan_blend(s);
    cuts += !planned;
    if (!planned && trace) { static int n; if (n++ < 30) x86_log("[fps60] step %u: a cut (the camera changed or jumped), the game's picture\n", s); }
    blending = planned && (test_k || (on_time && on_time_run >= 64 && (int32_t)(s - hold_until) >= 0));
    memcpy(entry_regs, c->r, sizeof entry_regs);
    uint64_t r0 = host_ticks_ns();
    race_render(c, !blending);
    step_tris = glide_stats.tris;
    uint64_t hid = host_ticks_ns() - r0;
    hid_sum += hid; if (hid > hid_max) hid_max = hid; if (hid < hid_min) hid_min = hid;
    if (!blending) {
        last_tris = step_tris;
        fallbacks++;
        if (trace == 3) x86_log("[fps60] picture at %.3f ms, step %u, alpha 1.000 (the game's)\n", host_ticks_ns() / 1e6, s);
        if (test_k) dump_picture(s, 65536);
        stats(0);
        return 1;
    }
    memcpy(post_regs, c->r, sizeof post_regs);
    if (test_k) test_pictures(c, s);
    else pictures(c, mode, s);
    return 1;
}

/* simtest.c's hook on the race picture (0x4bc680) calls this first: 1 when the picture was drawn here */
int nfs3_fps60_frame(X86 *c) { return nfs3_in_race && fps60_frame(c); }

/* ---- settings: a row on the overlay's Graphics page (settings.ini), NFSPC_FPS60 overrides at start */
static const char *const fps_choices[] = { "Original (64 fps)", "60 fps (experimental)", "120 fps (experimental)" };
static const char *const fps_values[] = { "64", "60", "120" };
static void apply_fps(int choice, int at_start) {
    if (at_start && getenv("NFSPC_FPS60")) return;
    want_mode = choice < 0 ? 0 : choice > 2 ? 2 : choice;
}

static int test_swap(void) { return 0; }
static void test_report(void) {
    if (test_k && test_steps)
        x86_log("[nfs3] 60 fps test: %u pictures in %u steps; pixels differing from the game's own picture: alpha 1 %.4f, the game's picture again %.4f (average share); %u cuts, %u triangle checks failed, smallest triangle ratio %.3f\n",
                test_pics, test_steps, diff_alpha1 / test_steps, diff_control / test_steps, cuts, tri_fails, min_tri_pct / 1000.0);
}

void nfs3_fps60_setup(void) {
    const char *e = getenv("NFSPC_FPS60");
    if (e) want_mode = atoi(e) < 0 ? 0 : atoi(e) > 2 ? 2 : atoi(e);
    if ((e = getenv("NFSPC_FPS60_ALPHA"))) fixed_q16 = (int)(atof(e) * 65536.0);
    trace = getenv("NFSPC_FPS60_TRACE") ? atoi(getenv("NFSPC_FPS60_TRACE")) : 0;
    if ((e = getenv("NFSPC_FPS60_TEST"))) test_k = atoi(e) < 1 ? 1 : atoi(e);
    if ((e = getenv("NFSPC_FPS60_DUMP"))) {
        char t[1024];
        snprintf(t, sizeof t, "%s.txt", e);
        dump_f = fopen(e, "wb");
        dump_txt = fopen(t, "w");
        if (!dump_f || !dump_txt) { if (dump_f) fclose(dump_f); if (dump_txt) fclose(dump_txt); dump_f = dump_txt = NULL; }
    }
    if (test_k) {
        atexit(test_report);
        glide_swap_hook = test_swap;    /* the CPU path then draws each picture before the swap returns */
    }
    static const OverlayOption row = {
        .page = "Graphics", .label = "Race frame rate",
        .help = "60 and 120 fps are experimental: pacing can be uneven, Original is the tested mode. Races keep the game's 64 steps a second. 60 or 120 fps draws pictures at your screen's rate with the "
                "camera and the cars placed between the last two steps (smooth on 60 and 120 Hz screens; one step, 16 ms, "
                "of extra delay). A step the machine cannot keep up with, or a camera cut, is shown as the game draws it. "
                "Original shows the game's 64 a second.",
        .where = "Races; menus and movies stay as they are.",
        .choices = fps_choices, .n = 3, .def = 0, .key = "race_fps", .values = fps_values, .apply = apply_fps
    };
    host_add_option(&row);
}
