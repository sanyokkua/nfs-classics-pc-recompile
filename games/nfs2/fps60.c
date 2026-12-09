/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS II SE (Windows): races at 60 or 120 pictures a second, evenly paced.
 *
 * What the game does (found 2026-12-08, docs/PORTING-nfs2.md section 3b): the race loop (0x470070) runs the simulation
 * in steps of 4 ticks of its 130 Hz timer (32.5 a second, [0x53ed1c]), but its world advances in half-steps on the
 * timer's 65 Hz count ([0x50fc28]; the loop counts them in [0x53ed04]): every car's drawn position (car +0x9c..+0xa4)
 * and its wheels (+0x1ac..+0x1d8) move each half-step, the orientation (+0xc4..+0xe4) and the simulation position
 * (+0x08) each step, and the race picture (0x46dc90) is drawn after each half-step. So "Original" shows 65 different
 * pictures a second, unevenly on a 60 or 120 Hz screen.
 *
 * With this on, the game still draws its own picture after every half-step, as without it, but hidden (glide_hide):
 * everything its drawing does stays exactly as in Original. Until the next half-step is due, pictures are then drawn
 * at the chosen rate (60 or 120 a second), each with the drawn state between the last two half-steps (alpha = time
 * since this half-step's count / its length: one half-step, about 15 ms, of delay). Only transforms are interpolated
 * (the shared 60/120 fps design, play-test 2026-12-08):
 *   - each car of the race's draw list ([0x50f918], [0x50fc0c] of them): drawn position, 3x3 orientation (16.16 rows,
 *     each interpolated and scaled to its interpolated length) and wheel positions;
 *   - the camera: the view the game builds for a picture (0x449d40: position, 3x3 matrix, its transpose and translation)
 *     is recorded at each half-step's own picture and, in a picture between, replaced by the interpolated one.
 * Everything else (track, HUD, smoke, the step's discrete state) stays at the newest half-step. A car or a camera that
 * jumped or turned too far in one half-step (a view change, a reset, a replay cut) is drawn at the newest half-step.
 * After each picture between, the car records and the game's whole data section (0x4c6000-0x5b9000, 1 MB: the camera
 * records, the view, and per-picture counters such as 0x4d7750, 0x4d7754 and 0x4ea410) are put back as the game's own
 * picture left them, and the game's other threads and callbacks are held while it is drawn: the simulation never sees
 * it (NFSPC_FPS60_CHECK=1: 0 data words differ after it). What the drawing writes on the heap (about 28,000 words a
 * picture at 0x20197c40-0x219b3f64: transformed vertices and other drawing scratch, rewritten by the next picture)
 * stays. Races load no textures (only the palette, before each picture), so the Glide state cannot disagree with it.
 *
 * The pause: the race loop keeps drawing the same half-step (the count does not move) as fast as it can, and the
 * pause's orbiting camera turns 2.1 degrees a picture; such pictures are paced to 60 a second (glide_pace), at any
 * Race frame rate and on any screen.
 *
 * Pacing: pictures at a fixed period (1/60 or 1/120 s), alpha from the time since the 65 Hz count changed (the timer
 * callback 0x451d00 records it). When a half-step's picture comes late (the loop is behind) or the pictures between
 * take too long, the race falls back to the game's own pictures for at least a second (hysteresis), and returns when
 * a second has fitted again, so the rate does not flip every step.
 *
 * Tests: NFSPC_FPS60=0|1|2 (Original, 60, 120), NFSPC_FPS60_ALPHA=<0..1> (every picture between at that alpha),
 * NFSPC_FPS60_TRACE=1 (statistics every 300 half-steps), 2 (one line per shown picture: alpha, camera, player car),
 * NFSPC_FPS60_NOCAM=1 / NOCARS=1 (leave the camera / the cars at the newest half-step), NFSPC_FPS60_CHECK=1|2 (the
 * data section, 2: and the heap, compared before and after each picture between; counts in the log, the data words
 * that differed in check_hits.txt after 400 pictures), NFSPC_PAUSE_TRACE=1 (the camera of each picture, with the
 * half-step count). */
#include "../../runtime/win32/win32.h"
#include "../../runtime/host/host.h"
#include "../../runtime/glide/glide.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int nfs2_in_race;                 /* simtest.c: inside the race loop */
void orig_f_0046dc90(X86 *c);
void orig_f_00449d40(X86 *c);
void orig_f_00451d00(X86 *c);

enum {
    FC65 = 0x50fc28,                     /* the timer's 65 Hz count */
    HALF = 0x53ed04,                     /* the race loop's half-step count (one picture each) */
    NCARS = 0x50fc0c, CARS = 0x50f918,   /* the cars the race draws: count, pointers */
    CAR_N = 0x690,                       /* a car record */
    D_LO = 0x4c6000, D_HI = 0x5b9000,    /* the game's data and .bss: put back after each picture between */
    HALF_NS = 15384615,                  /* 2 ticks of the 130 Hz timer */
    MAXCARS = 16,
};
/* a car's drawn transform: position +0x9c (3), orientation +0xc4 (3 rows of 3, 16.16), wheels +0x1ac (4 x 3) */
enum { C_POS = 0x9c, C_MAT = 0xc4, C_WHEEL = 0x1ac };
#define CUT_POS (8 << 16)                /* a jump of more than 8 units in one half-step (about 1.3 at top speed) */
#define CUT_COS 0.87                     /* or a turn of more than 30 degrees */
#define CAM_CUT_POS (16 << 16)

static volatile int want_mode;           /* 0 Original, 1 60 fps, 2 120 fps */
static int fixed_q16 = -1, trace, no_cam, no_cars;

typedef struct { uint32_t car; int32_t p[3], m[9], w[12]; } CarT;
typedef struct { int n; CarT c[MAXCARS]; } CarsT;
typedef struct { int ok; uint32_t cam; int32_t p[3], m[9]; } ViewT;
static CarsT cars[2];                    /* [cur], [!cur] = previous half-step */
static ViewT views[2][4];                /* per view number (0 main, 1 mirror, ...) */
static int cur;
static int valid;                        /* the previous half-step's transforms are there */
static uint32_t last_half;

/* 0x449d40 hook state */
static int capture;                      /* the half-step's own picture: record the views */
static int override_q16 = -1;            /* a picture between: replace the views */

/* the 65 Hz count's time (the timer callback) */
static volatile uint64_t fc_ns;
static volatile uint32_t fc_val;

/* statistics and hysteresis */
static uint64_t off_until;               /* Original pictures until then (hysteresis) */
static uint64_t avg_pic_ns;              /* the pictures' drawing time (running average) */
static uint64_t late_t[8];               /* the last 8 late half-steps (more in a second: Original for a second) */
static unsigned late_i;
static unsigned st_pics, st_halves, st_late, st_cut_cars, st_cut_cam, st_off;
static double st_pic_ms;

static void read_car(uint32_t a, CarT *t) {
    t->car = a;
    for (int i = 0; i < 3; i++) t->p[i] = (int32_t)rd32(a + C_POS + 4 * i);
    for (int i = 0; i < 9; i++) t->m[i] = (int32_t)rd32(a + C_MAT + 4 * i);
    for (int i = 0; i < 12; i++) t->w[i] = (int32_t)rd32(a + C_WHEEL + 4 * i);
}

static void snapshot_cars(CarsT *s) {
    uint32_t n = rd32(NCARS);
    s->n = 0;
    for (uint32_t i = 0; i < n && s->n < MAXCARS; i++) {
        uint32_t a = rd32(CARS + 4 * i);
        if (a >= 0x20000000u && a + CAR_N <= x86_mem_top()) read_car(a, &s->c[s->n++]);
    }
}

static int32_t lerp(int32_t a, int32_t b, int q16) { return a + (int32_t)(((int64_t)b - a) * q16 >> 16); }

/* rows of two rotations (16.16): too far apart is a cut */
static int turned(const int32_t *a, const int32_t *b) {
    for (int r = 0; r < 3; r++) {
        double d = 0, la = 0, lb = 0;
        for (int k = 0; k < 3; k++) {
            d += (double)a[3 * r + k] * b[3 * r + k];
            la += (double)a[3 * r + k] * a[3 * r + k];
            lb += (double)b[3 * r + k] * b[3 * r + k];
        }
        if (la <= 0 || lb <= 0 || d < CUT_COS * sqrt(la * lb)) return 1;
    }
    return 0;
}
static int jumped(const int32_t *a, const int32_t *b, int64_t lim) {
    for (int k = 0; k < 3; k++) { int64_t d = (int64_t)b[k] - a[k]; if (d > lim || d < -lim) return 1; }
    return 0;
}

/* rows interpolated, then made orthonormal again (Gram-Schmidt in row order) with each row's length kept as the
 * newest one's (the game's rows are unit vectors in 16.16; the camera's may carry a flip) */
static void lerp_mat(const int32_t *a, const int32_t *b, int q16, int32_t *o) {
    /* each row: interpolated, then scaled to the interpolated length (the rows turn on the arc between the two
     * half-steps; the game's own small non-orthogonality of its 16.16 rows is kept, as Gram-Schmidt would not) */
    double t = q16 / 65536.0;
    for (int i = 0; i < 3; i++) {
        double r[3], la = 0, lb = 0, l = 0;
        for (int k = 0; k < 3; k++) {
            r[k] = a[3 * i + k] + (b[3 * i + k] - (double)a[3 * i + k]) * t;
            la += (double)a[3 * i + k] * a[3 * i + k];
            lb += (double)b[3 * i + k] * b[3 * i + k];
            l += r[k] * r[k];
        }
        double want = sqrt(la) + (sqrt(lb) - sqrt(la)) * t;
        l = sqrt(l);
        for (int k = 0; k < 3; k++) o[3 * i + k] = l > 0 ? (int32_t)lrint(r[k] * want / l) : b[3 * i + k];
    }
}

/* the cars between the two half-steps; returns how many were cut (left at the newest) */
static int write_cars(int q16) {
    const CarsT *A = &cars[!cur], *B = &cars[cur];
    int cuts = 0;
    for (int i = 0; i < B->n; i++) {
        const CarT *b = &B->c[i], *a = NULL;
        for (int j = 0; j < A->n; j++) if (A->c[j].car == b->car) { a = &A->c[j]; break; }
        if (!a) continue;
        if (jumped(a->p, b->p, CUT_POS) || turned(a->m, b->m)) { cuts++; continue; }
        int32_t m[9];
        lerp_mat(a->m, b->m, q16, m);
        for (int k = 0; k < 3; k++) wr32(b->car + C_POS + 4 * k, (uint32_t)lerp(a->p[k], b->p[k], q16));
        for (int k = 0; k < 9; k++) wr32(b->car + C_MAT + 4 * k, (uint32_t)m[k]);
        for (int k = 0; k < 12; k++) wr32(b->car + C_WHEEL + 4 * k, (uint32_t)lerp(a->w[k], b->w[k], q16));
    }
    return cuts;
}

/* ---- the camera: 0x449d40 (eax camera, edx out, ebx view number) writes the picture's view at out: position (3),
 * matrix (9, rows, 16.16) at +0x0c, translation = matrix x -position at +0x30, the transpose at +0x3c */
static void write_view(uint32_t out, const int32_t *p, const int32_t *m) {
    for (int k = 0; k < 3; k++) wr32(out + 4 * k, (uint32_t)p[k]);
    for (int k = 0; k < 9; k++) wr32(out + 0x0c + 4 * k, (uint32_t)m[k]);
    for (int r = 0; r < 3; r++) {
        int64_t s = 0;
        for (int k = 0; k < 3; k++) s += (int64_t)(-p[k]) * m[3 * r + k];
        wr32(out + 0x30 + 4 * r, (uint32_t)(int32_t)(s >> 16));
    }
    for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) wr32(out + 0x3c + 4 * (3 * r + k), (uint32_t)m[3 * k + r]);
}

static unsigned cam_cut_now;
void f_00449d40(X86 *c) {
    uint32_t cam = c->r[EAX], out = c->r[EDX], view = c->r[EBX] & 3;
    orig_f_00449d40(c);
    static int pause_trace = -1;
    if (pause_trace < 0) pause_trace = getenv("NFSPC_PAUSE_TRACE") != NULL;
    if (pause_trace && view == 0)        /* the camera per picture with the race step (constant while paused) */
        x86_log("[pause] %.3f ms step %u half %u cam %d %d %d\n", host_ticks_ns() / 1e6, rd32(0x53ed1c), rd32(HALF), (int)rd32(out),
                (int)rd32(out + 4), (int)rd32(out + 8));
    if (capture) {
        ViewT *v = &views[cur][view];
        v->ok = 1;
        v->cam = cam;
        for (int k = 0; k < 3; k++) v->p[k] = (int32_t)rd32(out + 4 * k);
        for (int k = 0; k < 9; k++) v->m[k] = (int32_t)rd32(out + 0x0c + 4 * k);
    } else if (override_q16 >= 0 && !no_cam) {
        const ViewT *a = &views[!cur][view], *b = &views[cur][view];
        if (!a->ok || !b->ok || a->cam != b->cam) return;
        if (jumped(a->p, b->p, CAM_CUT_POS) || turned(a->m, b->m)) { cam_cut_now++; return; }
        int32_t p[3], m[9];
        for (int k = 0; k < 3; k++) p[k] = lerp(a->p[k], b->p[k], override_q16);
        lerp_mat(a->m, b->m, override_q16, m);
        write_view(out, p, m);
    }
}

/* the timer callback (130 Hz): the time the 65 Hz count changed */
void f_00451d00(X86 *c) {
    orig_f_00451d00(c);
    uint32_t v = rd32(FC65);
    if (v != fc_val) { fc_val = v; fc_ns = host_ticks_ns(); }
}

static void race_render(X86 *c, int show) {
    glide_hide = !show;
    orig_f_0046dc90(c);
    glide_hide = 0;
}

/* one picture between: transforms written, drawn, everything put back */
static uint8_t save_data[D_HI - D_LO], save_cars[MAXCARS][CAR_N];
static uint32_t entry_regs[8];
/* NFSPC_FPS60_CHECK=1 (test): the game's data and the cars compared before and after each picture between; words
 * that differ are counted (they would be what the simulation could see of it) */
static int check;
static uint8_t *chk_data;
static uint8_t *chk_heap;
static uint32_t chk_heap_n;
static void check_before(void) {
    if (!chk_data) chk_data = malloc(D_HI - D_LO);
    memcpy(chk_data, M + D_LO, D_HI - D_LO);
    if (check == 2) {
        chk_heap_n = x86_mem_top() - 0x20000000u;
        static uint32_t cap;
        if (chk_heap_n > cap) { cap = chk_heap_n; chk_heap = realloc(chk_heap, cap); }
        memcpy(chk_heap, M + 0x20000000u, chk_heap_n);
    }
}
static unsigned chk_words, chk_pics;
static void check_after(void) {
    const uint32_t *a = (const uint32_t *)chk_data, *b = (const uint32_t *)(M + D_LO);
    unsigned n = 0;
    static uint32_t *hits;
    if (!hits) hits = calloc((D_HI - D_LO) / 4, 4);
    for (uint32_t i = 0; i < (D_HI - D_LO) / 4; i++)
        if (a[i] != b[i]) {
            hits[i]++;
            if (n < 8 && chk_pics < 4) x86_log("[fps60] check: %08x %08x -> %08x\n", D_LO + 4 * i, a[i], b[i]);
            n++;
        }
    static unsigned chk_heap_words;
    static uint32_t hmin = ~0u, hmax;
    if (check == 2) {
        const uint32_t *h = (const uint32_t *)chk_heap, *g = (const uint32_t *)(M + 0x20000000u);
        unsigned k = 0;
        for (uint32_t i = 0; i < chk_heap_n / 4; i++)
            if (h[i] != g[i] && !x86_in_stack(0x20000000u + 4 * i)) {
                if (4 * i < hmin) hmin = 4 * i;
                if (4 * i > hmax) hmax = 4 * i;
                if (k < 16 && chk_pics < 6) x86_log("[fps60] check: heap %08x %08x -> %08x\n", 0x20000000u + 4 * i, h[i], g[i]);
                k++;
            }
        chk_heap_words += k;
    }
    chk_words += n;
    if (chk_pics + 1 == 400) {
        FILE *f = fopen("check_hits.txt", "w");
        for (uint32_t i = 0; f && i < (D_HI - D_LO) / 4; i++) if (hits[i]) fprintf(f, "%08x %u\n", D_LO + 4 * i, hits[i]);
        if (f) fclose(f);
    }
    if (++chk_pics % 100 == 0) x86_log("[fps60] check: %u pictures between, %u data and %u heap words changed by them (heap %08x-%08x)\n", chk_pics, chk_words, chk_heap_words, 0x20000000u + hmin, 0x20000000u + hmax);
}
static void picture_between(X86 *c, int q16) {
    x86_hold_callbacks_begin();          /* the sound mixer and timer must not see these values */
    x86_hold_threads = 1;                /* nor the game's other threads */
    const CarsT *B = &cars[cur];
    if (check) check_before();
    memcpy(save_data, M + D_LO, D_HI - D_LO);
    for (int i = 0; i < B->n; i++) memcpy(save_cars[i], M + B->c[i].car, CAR_N);
    if (!no_cars) st_cut_cars += (unsigned)write_cars(q16);
    uint32_t regs[8];
    memcpy(regs, c->r, sizeof regs);
    memcpy(c->r, entry_regs, sizeof regs);   /* as at the game's call (its return address is still on the stack) */
    override_q16 = q16;
    cam_cut_now = 0;
    race_render(c, 1);
    override_q16 = -1;
    st_cut_cam += cam_cut_now;
    memcpy(c->r, regs, sizeof regs);
    if (trace == 2) {
        uint32_t car = rd32(0x508a60);
        x86_log("[fps60] picture %.3f ms half %u alpha %.3f cam %d %d %d fwd %d %d %d car %d %d %d\n", host_ticks_ns() / 1e6,
                rd32(HALF), q16 / 65536.0, (int)rd32(0x5200b4), (int)rd32(0x5200b8), (int)rd32(0x5200bc),
                (int)rd32(0x5200b4 + 0x24), (int)rd32(0x5200b4 + 0x28), (int)rd32(0x5200b4 + 0x2c),
                car ? (int)rd32(car + C_POS) : 0, car ? (int)rd32(car + C_POS + 4) : 0, car ? (int)rd32(car + C_POS + 8) : 0);
    }
    for (int i = 0; i < B->n; i++) memcpy(M + B->c[i].car, save_cars[i], CAR_N);
    memcpy(M + D_LO, save_data, D_HI - D_LO);
    if (check) check_after();
    x86_hold_threads = 0;
    x86_hold_callbacks = 0;
}

static void stats(void) {
    if (!trace || ++st_halves < 300) return;
    x86_log("[nfs2] 60 fps: %.2f pictures between per half-step (%.2f ms each), %u late half-steps, %u in Original "
            "(hysteresis), cuts: %u cars, %u camera\n",
            st_pics / 300.0, st_pics ? st_pic_ms / st_pics : 0.0, st_late, st_off, st_cut_cars, st_cut_cam);
    st_halves = st_pics = st_late = st_off = st_cut_cars = st_cut_cam = 0;
    st_pic_ms = 0;
}

static int blending;                     /* this half-step shows pictures between (else the game's own) */

/* pictures between at the chosen rate until the next half-step is due (the 65 Hz count changes) */
static void pictures(X86 *c, int mode, uint32_t fc, uint64_t t_half) {
    const uint64_t period = mode == 2 ? 1000000000ull / 120 : 1000000000ull / 60;
    static uint64_t next_t;
    uint64_t now = host_ticks_ns();
    if (next_t + period < now) next_t = now;
    while (rd32(FC65) == fc) {
        now = host_ticks_ns();
        if (next_t > now) { win32_unlocked_sleep_ns(next_t - now < 1000000 ? next_t - now : 1000000); continue; }
        int64_t q16 = (int64_t)((now - t_half) * 65536 / HALF_NS);
        if (q16 > 65536) q16 = 65536;
        if (q16 < 0) q16 = 0;
        if (fixed_q16 >= 0) q16 = fixed_q16;
        uint64_t t0 = host_ticks_ns();
        picture_between(c, (int)q16);
        double ms = (host_ticks_ns() - t0) / 1e6;
        st_pic_ms += ms;
        st_pics++;
        /* too slow for the rate on average (32 pictures): Original for at least a second */
        avg_pic_ns = (avg_pic_ns * 31 + (uint64_t)(ms * 1e6)) / 32;
        if (avg_pic_ns > period * 8 / 10) { off_until = host_ticks_ns() + 1000000000ull; avg_pic_ns = 0; }
        next_t += period;
    }
}

static int fps60_frame(X86 *c) {
    int mode = want_mode;
    if (!mode) { valid = 0; return 0; }
    uint32_t h = rd32(HALF), fc = rd32(FC65);
    uint64_t now = host_ticks_ns();
    int consecutive = valid && h == last_half + 1;
    cur = !cur;
    snapshot_cars(&cars[cur]);
    for (int v = 0; v < 4; v++) views[cur][v].ok = 0;
    last_half = h;
    valid = 1;
    /* this half-step's time: when the 65 Hz count changed; a half-step drawn late (the loop behind) is shown as the
     * game draws it */
    uint64_t t_half = fc_ns;
    int late = !t_half || now - t_half > HALF_NS * 3 / 4;
    if (late && consecutive) {
        st_late++;
        if (now - late_t[late_i & 7] < 1000000000ull) off_until = now + 1000000000ull;   /* 8 in a second */
        late_t[late_i++ & 7] = now;
    }
    int fits = now >= off_until;
    if (!fits) st_off++;
    blending = consecutive && fits && !late;
    capture = 1;
    memcpy(entry_regs, c->r, sizeof entry_regs);
    race_render(c, !blending);
    capture = 0;
    if (trace == 2)                                   /* the half-step's own view, for checking pictures between */
        x86_log("[fps60] key half %u cam %d %d %d fwd %d %d %d\n", h, (int)rd32(0x5200b4), (int)rd32(0x5200b8),
                (int)rd32(0x5200bc), (int)rd32(0x5200b4 + 0x24), (int)rd32(0x5200b4 + 0x28), (int)rd32(0x5200b4 + 0x2c));
    stats();
    if (!blending) return 1;
    uint32_t post[8];
    memcpy(post, c->r, sizeof post);
    pictures(c, mode, fc, t_half);
    memcpy(c->r, post, sizeof post);
    return 1;
}

void f_0046dc90(X86 *c) {                 /* one race picture (eax: the view setting) */
    static uint32_t last_h = ~0u;
    uint32_t h = rd32(HALF);
    int still = h == last_h;              /* the race stands (the pause): the game redraws as fast as it can */
    last_h = h;
    if (nfs2_in_race && still) {          /* at most 60 a second, as on a Voodoo, whatever the screen's rate */
        valid = 0;
        glide_pace = 1;
        orig_f_0046dc90(c);
        glide_pace = 0;
        return;
    }
    if (nfs2_in_race && fps60_frame(c)) return;
    orig_f_0046dc90(c);
}

/* ---- settings: a row on the overlay's Graphics page (settings.ini), NFSPC_FPS60 overrides at start */
static const char *const fps_choices[] = { "Original (65 fps)", "60 fps (experimental)", "120 fps (experimental)" };
static const char *const fps_values[] = { "33", "60", "120" };
static void apply_fps(int choice, int at_start) {
    if (at_start && getenv("NFSPC_FPS60")) return;
    want_mode = choice < 0 ? 0 : choice > 2 ? 2 : choice;
}

void nfs2_fps60_setup(void) {
    const char *e = getenv("NFSPC_FPS60");
    if (e) want_mode = atoi(e) < 0 ? 0 : atoi(e) > 2 ? 2 : atoi(e);
    if ((e = getenv("NFSPC_FPS60_ALPHA"))) fixed_q16 = (int)(atof(e) * 65536.0);
    trace = getenv("NFSPC_FPS60_TRACE") ? atoi(getenv("NFSPC_FPS60_TRACE")) : 0;
    no_cam = getenv("NFSPC_FPS60_NOCAM") != NULL;
    no_cars = getenv("NFSPC_FPS60_NOCARS") != NULL;
    check = getenv("NFSPC_FPS60_CHECK") ? atoi(getenv("NFSPC_FPS60_CHECK")) : 0;
    static const OverlayOption row = {
        .page = "Graphics", .label = "Race frame rate",
        .help = "60 and 120 fps are experimental: pacing can be uneven, Original is the tested mode. The game moves its cars 65 times a second and shows each, unevenly on a 60 or 120 Hz screen. 60 or 120 fps "
                "shows evenly paced pictures with the cars and camera between the last two moves (15 ms of extra delay).",
        .where = "Races; menus and movies stay as they are.",
        .choices = fps_choices, .n = 3, .def = 0, .key = "race_fps", .values = fps_values, .apply = apply_fps
    };
    host_add_option(&row);
}
