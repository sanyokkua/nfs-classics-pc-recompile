/* SPDX-License-Identifier: MIT
 * NFS SE (Windows): races at 60 or 120 pictures a second. The race simulation keeps its fixed step (33.3 a second: a
 * step every 3 ticks of the game's 100 Hz timer); the pictures in between show the cars and the camera between the last
 * two steps.
 *
 * The main loop (0x455e8a) runs the steps that are due, then draws one race frame (0x44cc74). With this on, that frame
 * is drawn as the game does but not shown (so everything the game's drawing leaves behind stays exactly as without
 * this). Then k + 1 pictures are shown, evenly spaced over the step (k = 1 for 60 fps, 3 for 120 fps), picture i with
 * the poses at t = i / (k + 1) between the previous step and this one; the last one (t = 1) is this step's own pose. That
 * is one step (30 ms) of delay.
 *
 * What is interpolated: the transforms only (2026-12-08; before, every memory word that moved smoothly was blended on
 * its own, and the camera's position could be blended while its rotation or the car's was not: the car jumped, changed
 * size and vanished for a picture). The cars (table 0x509e1c, [0x509e14] of them): position +0/+4/+8 (16.16), the
 * rotation matrix +0x24..+0x44 (3 x 3, 16.16; interpolated and made orthonormal again), the vector +0x78/+0x7c, the
 * heading +0x10 (16 bits, with wrap). The camera (the view object, [0x511fe0]): position +0x10 and its copy +0x1c, the
 * matrices +0x94 (main) and +0xb8 (mirror), the heading +0x78. Everything else (track slices, draw windows, LOD, wheels,
 * HUD, sky) stays at this step: the drawing derives the drawn pose from these fields (0x428918, 0x45a3e8).
 * Before each picture the car records and the view object get the values they had before the step's own drawing (the
 * drawing writes per-step fields into them, such as the drawn position copy at +0x359), and after it the values they
 * had before the picture: the simulation never sees a picture's values.
 *
 * Cuts: a step where the camera moved more than CUT_POS or turned more than CUT_COS, or the view changed (mode, camera,
 * target), is not interpolated (the pictures show this step's pose). A car that moved more than CUT_POS (a reset) keeps
 * this step's pose. Confidence check: a picture that drew a different set of cars than the step's own drawing, or far
 * fewer polygons, is not shown; this step's pose is drawn and shown instead (counted in the trace).
 *
 * Pacing: the number of pictures (k + 1) must fit in a step after the game's own drawing (measured costs). When it does
 * not, 120 fps drops to 60 and 60 to the step's own picture (33 fps), for at least a second; it goes up again when the
 * cost has fitted for a second. The game's timer and sound callbacks wait while a picture is drawn (they must not see
 * its values); callbacks already waiting run first. The simulation is the same as without this, step by step.
 *
 * Tests: NFSPC_FPS60=0|1|2 (Original, 60, 120), NFSPC_FPS60_FORCE=1 (every consecutive step gets its k + 1 pictures,
 * whatever the time: for a loaded machine), NFSPC_FPS60_ALPHA=<0..1> (every picture at that t), NFSPC_FPS60_TRACE=1
 * (statistics every 300 steps; 2: also every rejected picture), NFSPC_FPS60_SIMLOG=1 (the player's car every 100 steps,
 * in every mode; NFSPC_FPS60_SIMLOG_EVERY=n: every n), NFSPC_FPS60_SIMDUMP=1 (the whole record), NFSPC_FPS60_RAWDUMP=
 * step:prefix (the game's data and heap at 6 steps, raw), NFSPC_FPS60_NOCHECK=1 (no confidence check).
 * NFSPC_NFS1_NEAR_FINISH=step[:past]: from that step on the player's car is moved along the road from 40 track nodes
 * before the finish line to `past` nodes (8) behind it: a race's end on any open road without driving there. */
#include "win32/win32.h"
#include "host/host.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int nfs1_race_render(X86 *c, int show);   /* render.c; show 2: shown only if nfs1_fps60_picture_ok() */
extern unsigned nfs1_polygons;            /* render.c: polygons drawn (fillers called) */

enum {
    G_STEP = 0x4c5590,                   /* steps done this race */
    G_VIEW = 0x511fe0,                   /* the view object in use */
    G_NCARS = 0x509e14, G_CARS = 0x509e1c,
    G_PLAYER = 0x4fbb08,                 /* the player's index in the car table */
    G_FINISH = 0x509d58,                 /* the finish line's track node (0x440b8b) */
    G_NODES = 0x505038,                  /* the road's nodes, 36 bytes each, position at +8 */
    MAX_CARS = 8,
    CAR_BYTES = 0x800, VIEW_BYTES = 0x100,
    STEP_NS = 30000000,                  /* 3 ticks of 10 ms */
    CUT_POS = 0x60000,                   /* 6 units (16.16) in one step: a cut or a reset */
    HOLD_STEPS = 33,                     /* about a second */
};
static const double CUT_COS = 0.866;     /* 30 degrees in one step */

static volatile int want_mode;           /* 0 Original, 1 60 fps, 2 120 fps */
static int fixed_q16 = -1, trace, simlog, force, nocheck;

/* ---- the transforms of one step */
typedef struct { int32_t pos[3], m[9], v[2]; uint16_t head; uint32_t addr; } CarPose;
typedef struct {
    uint32_t view, mode, cam, target;
    int32_t pos[3], pos2[3], m[9], mm[9]; uint16_t head;
    int ncars;
    CarPose car[MAX_CARS];
} Poses;
static Poses pose[2];                    /* [0] the previous step, [1] this step */

static void get_m(int32_t *m, uint32_t a) { for (int i = 0; i < 9; i++) m[i] = (int32_t)rd32(a + 4u * (uint32_t)i); }
static void get_v3(int32_t *p, uint32_t a) { for (int i = 0; i < 3; i++) p[i] = (int32_t)rd32(a + 4u * (uint32_t)i); }
static void take_poses(Poses *p) {
    p->view = rd32(G_VIEW);
    p->mode = rd32(p->view); p->cam = rd32(p->view + 0x88); p->target = rd32(p->view + 0x28);
    get_v3(p->pos, p->view + 0x10); get_v3(p->pos2, p->view + 0x1c);
    get_m(p->m, p->view + 0x94); get_m(p->mm, p->view + 0xb8);
    p->head = (uint16_t)rd32(p->view + 0x78);
    uint32_t n = rd32(G_NCARS);
    p->ncars = n > MAX_CARS ? MAX_CARS : (int)n;
    for (int i = 0; i < p->ncars; i++) {
        CarPose *c = &p->car[i];
        c->addr = rd32(G_CARS + 4u * (uint32_t)i);
        if (c->addr < 0x400000) { c->addr = 0; continue; }
        get_v3(c->pos, c->addr);
        get_m(c->m, c->addr + 0x24);
        c->v[0] = (int32_t)rd32(c->addr + 0x78); c->v[1] = (int32_t)rd32(c->addr + 0x7c);
        c->head = (uint16_t)rd32(c->addr + 0x10);
    }
}

static int far_apart(const int32_t *a, const int32_t *b) {
    for (int i = 0; i < 3; i++) { int64_t d = (int64_t)a[i] - b[i]; if (d > CUT_POS || d < -CUT_POS) return 1; }
    return 0;
}
/* the smallest cosine between matching rows (the rows are about 65536 long) */
static double min_row_cos(const int32_t *a, const int32_t *b) {
    double lo = 1;
    for (int r = 0; r < 3; r++) {
        double d = 0, na = 0, nb = 0;
        for (int i = 0; i < 3; i++) { d += (double)a[3 * r + i] * b[3 * r + i]; na += (double)a[3 * r + i] * a[3 * r + i]; nb += (double)b[3 * r + i] * b[3 * r + i]; }
        double c = na > 0 && nb > 0 ? d / sqrt(na * nb) : 0;
        if (c < lo) lo = c;
    }
    return lo;
}
static int32_t lerp(int32_t a, int32_t b, double t) { return (int32_t)lround(a + ((double)b - a) * t); }
static uint16_t lerp_angle(uint16_t a, uint16_t b, double t) { return (uint16_t)(a + (int16_t)lround((int16_t)(uint16_t)(b - a) * t)); }
/* rows interpolated, then made orthonormal again (Gram-Schmidt), each row as long as interpolated between the steps */
static void lerp_m(int32_t *out, const int32_t *a, const int32_t *b, double t) {
    double r[3][3], len[3];
    for (int i = 0; i < 3; i++) {
        double la = 0, lb = 0;
        for (int j = 0; j < 3; j++) {
            r[i][j] = a[3 * i + j] + ((double)b[3 * i + j] - a[3 * i + j]) * t;
            la += (double)a[3 * i + j] * a[3 * i + j]; lb += (double)b[3 * i + j] * b[3 * i + j];
        }
        len[i] = sqrt(la) + (sqrt(lb) - sqrt(la)) * t;
    }
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < i; k++) {
            double d = 0;
            for (int j = 0; j < 3; j++) d += r[i][j] * r[k][j];
            for (int j = 0; j < 3; j++) r[i][j] -= d * r[k][j];
        }
        double n = sqrt(r[i][0] * r[i][0] + r[i][1] * r[i][1] + r[i][2] * r[i][2]);
        if (n < 1e-9) { for (int j = 0; j < 9; j++) out[j] = b[j]; return; }
        for (int j = 0; j < 3; j++) r[i][j] /= n;
    }
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) out[3 * i + j] = (int32_t)lround(r[i][j] * len[i]);
}
static void put_m(uint32_t a, const int32_t *m) { for (int i = 0; i < 9; i++) wr32(a + 4u * (uint32_t)i, (uint32_t)m[i]); }
static void put_v3(uint32_t a, const int32_t *p) { for (int i = 0; i < 3; i++) wr32(a + 4u * (uint32_t)i, (uint32_t)p[i]); }
static void put_lo16(uint32_t a, uint16_t v) { wr32(a, (rd32(a) & 0xffff0000u) | v); }

/* is this step interpolated (the camera, the view), and which cars */
static int cut;
static uint8_t car_ok[MAX_CARS];
static void judge(void) {
    const Poses *a = &pose[0], *b = &pose[1];
    cut = a->view != b->view || a->mode != b->mode || a->cam != b->cam || a->target != b->target ||
          far_apart(a->pos, b->pos) || min_row_cos(a->m, b->m) < CUT_COS || min_row_cos(a->mm, b->mm) < CUT_COS ||
          a->ncars != b->ncars;
    for (int i = 0; i < b->ncars; i++)
        car_ok[i] = !cut && a->car[i].addr && a->car[i].addr == b->car[i].addr && !far_apart(a->car[i].pos, b->car[i].pos) &&
                    min_row_cos(a->car[i].m, b->car[i].m) >= 0.707;
}

static void write_poses(double t) {
    const Poses *a = &pose[0], *b = &pose[1];
    if (cut) return;
    int32_t p[3], m[9];
    for (int i = 0; i < 3; i++) p[i] = lerp(a->pos[i], b->pos[i], t);
    put_v3(b->view + 0x10, p);
    for (int i = 0; i < 3; i++) p[i] = lerp(a->pos2[i], b->pos2[i], t);
    put_v3(b->view + 0x1c, p);
    lerp_m(m, a->m, b->m, t); put_m(b->view + 0x94, m);
    lerp_m(m, a->mm, b->mm, t); put_m(b->view + 0xb8, m);
    put_lo16(b->view + 0x78, lerp_angle(a->head, b->head, t));
    for (int i = 0; i < b->ncars; i++) {
        if (!car_ok[i]) continue;
        const CarPose *ca = &a->car[i], *cb = &b->car[i];
        for (int j = 0; j < 3; j++) p[j] = lerp(ca->pos[j], cb->pos[j], t);
        put_v3(cb->addr, p);
        lerp_m(m, ca->m, cb->m, t); put_m(cb->addr + 0x24, m);
        wr32(cb->addr + 0x78, (uint32_t)lerp(ca->v[0], cb->v[0], t));
        wr32(cb->addr + 0x7c, (uint32_t)lerp(ca->v[1], cb->v[1], t));
        put_lo16(cb->addr + 0x10, lerp_angle(ca->head, cb->head, t));
    }
}

/* ---- the objects' memory: before the step's drawing (pre), after it (post) and before a picture (cur) */
typedef struct { uint32_t addr, n; } Range;
static Range rg[MAX_CARS + 1];
static int nrg;
static uint8_t pre[(MAX_CARS + 1) * CAR_BYTES], post[(MAX_CARS + 1) * CAR_BYTES], cur[(MAX_CARS + 1) * CAR_BYTES];
static void ranges(void) {
    nrg = 0;
    rg[nrg++] = (Range){ pose[1].view, VIEW_BYTES };
    for (int i = 0; i < pose[1].ncars; i++)
        if (pose[1].car[i].addr) rg[nrg++] = (Range){ pose[1].car[i].addr, CAR_BYTES };
}
static void save(uint8_t *to) { size_t o = 0; for (int i = 0; i < nrg; i++) { memcpy(to + o, M + rg[i].addr, rg[i].n); o += rg[i].n; } }
static void load(const uint8_t *from) { size_t o = 0; for (int i = 0; i < nrg; i++) { memcpy(M + rg[i].addr, from + o, rg[i].n); o += rg[i].n; } }
/* the state before the step's drawing; a word another thread changed since that drawing keeps its value */
static void load_pre(void) {
    size_t o = 0;
    for (int i = 0; i < nrg; i++) {
        uint32_t *m = (uint32_t *)(M + rg[i].addr);
        const uint32_t *p = (const uint32_t *)(pre + o), *q = (const uint32_t *)(post + o);
        for (uint32_t w = 0; w < rg[i].n / 4; w++) if (m[w] == q[w]) m[w] = p[w];
        o += rg[i].n;
    }
}

/* ---- the confidence check: the cars drawn (0x45a724 the body, 0x45a768 the player's own in the cockpit) */
static int counting;
static uint32_t drawn_mask, step_mask;
static unsigned step_polys;
static void count_car(uint32_t car) {
    if (!counting) return;
    for (int i = 0; i < pose[1].ncars; i++) if (pose[1].car[i].addr == car) drawn_mask |= 1u << i;
}
void orig_f_0045a724(X86 *c);
void f_0045a724(X86 *c) { count_car(c->r[EAX]); orig_f_0045a724(c); }
void orig_f_0045a768(X86 *c);
void f_0045a768(X86 *c) { count_car(c->r[EAX]); orig_f_0045a768(c); }

static unsigned rejected, rej_cars, rej_polys;
int nfs1_fps60_picture_ok(void) {
    if (nocheck) return 1;
    int cars = drawn_mask == step_mask;
    int polys = nfs1_polygons * 2 + 8 >= step_polys;     /* far fewer: a broken picture */
    if (cars && polys) return 1;
    rejected++; rej_cars += !cars; rej_polys += !polys;
    if (trace > 1) x86_log("[fps60] step %u: picture rejected (cars %x, step %x; polygons %u, step %u)\n", rd32(G_STEP),
                           drawn_mask, step_mask, nfs1_polygons, step_polys);
    return 0;
}

/* one picture at t (the objects as before the step's drawing, the poses at t); put back afterwards */
static int in_blend;
void orig_f_004640d0(X86 *c);
void f_004640d0(X86 *c) {                /* the sound streams' service: once per step, not in the pictures in between */
    if (in_blend) { c->r[ESP] += 4; return; }
    orig_f_004640d0(c);
}

static uint32_t entry_regs[8];          /* the frame function's arguments (Watcom passes them in registers) */
static void picture(X86 *c, double t) {
    x86_hold_callbacks_begin();          /* the sound mixer must not see the picture's values */
    x86_hold_threads = 1;                /* nor the game's other threads */
    save(cur);
    load_pre();
    write_poses(t);
    uint32_t regs[8];
    memcpy(regs, c->r, sizeof regs);
    memcpy(c->r, entry_regs, sizeof regs);   /* as at the game's call (its return address is still on the stack) */
    in_blend = 1;
    counting = 1; drawn_mask = 0; nfs1_polygons = 0;
    int shown = nfs1_race_render(c, 2);
    counting = 0;
    memcpy(c->r, entry_regs, sizeof regs);
    if (!shown) {                        /* rejected: this step's own pose instead */
        load(cur);
        load_pre();
        nfs1_race_render(c, 1);
    }
    in_blend = 0;
    memcpy(c->r, regs, sizeof regs);
    load(cur);
    x86_hold_threads = 0;
    x86_hold_callbacks = 0;
}

/* ---- statistics (NFSPC_FPS60_TRACE) */
static unsigned st_steps, st_pics, st_cut, st_level[3], st_restart;
static uint64_t st_gap_sum, st_gap_max, st_gaps, last_present;
static void presented(void) {
    uint64_t now = host_ticks_ns();
    if (last_present && now - last_present < 200000000ull) {
        uint64_t g = now - last_present;
        st_gap_sum += g; st_gaps++; if (g > st_gap_max) st_gap_max = g;
    }
    last_present = now;
}
static uint64_t est_hid = 3000000, est_pic = 3300000;   /* the game's own drawing, one picture (averages) */
static void stats(void) {
    if (!trace || ++st_steps < 300) return;
    x86_log("[nfs1] 60 fps: %.2f pictures a step (levels 33/60/120: %u/%u/%u steps), %u cuts, %u restarts, %u rejected (cars %u, polygons %u), "
            "%.2f ms the game's, %.2f ms a picture, gap %.2f ms average %.2f max\n",
            st_pics / 300.0, st_level[0], st_level[1], st_level[2], st_cut, st_restart, rejected, rej_cars, rej_polys,
            est_hid / 1e6, est_pic / 1e6, st_gaps ? st_gap_sum / 1e6 / st_gaps : 0.0, st_gap_max / 1e6);
    st_steps = st_pics = st_cut = st_restart = rejected = rej_cars = rej_polys = 0;
    st_level[0] = st_level[1] = st_level[2] = 0;
    st_gap_sum = st_gap_max = st_gaps = 0;
}

static void sim_log(uint32_t st) {                      /* test: the simulation's state, the same in every mode */
    static uint32_t every;
    if (!every) every = getenv("NFSPC_FPS60_SIMLOG_EVERY") ? (uint32_t)atoi(getenv("NFSPC_FPS60_SIMLOG_EVERY")) : 100;
    if (!st || st % every) return;
    /* FNV-1a over the player's car record (0x800 bytes) without the fields the drawing writes (+0x350..+0x397) */
    uint32_t h = 2166136261u;
    for (uint32_t o = 0; o < 0x800; o += 4)
        if (o < 0x350 || o >= 0x398) h = (h ^ rd32(0x203362d0 + o)) * 16777619u;
    char cars[8 * 9 + 1] = "";                          /* each car's position, matrix and speeds (+0..+0x100) */
    for (uint32_t i = 0, n = rd32(0x509e14); i < n && i < 8; i++) {
        uint32_t ha = 2166136261u;
        for (uint32_t o = 0; o < 0x100; o += 4) ha = (ha ^ rd32(rd32(0x509e1c + 4 * i) + o)) * 16777619u;
        snprintf(cars + 9 * i, sizeof cars - 9 * i, "%08x%s", ha, i + 1 < n ? "," : "");
    }
    x86_log("[fps60] sim step %u cars %s car %08x %08x %08x %08x rec %08x\n", st, cars, rd32(0x203362d0), rd32(0x203362d4), rd32(0x203362d8), rd32(0x203362dc), h);
    if (getenv("NFSPC_FPS60_SIMDUMP")) for (uint32_t o = 0; o < 0x800; o += 4) x86_log("[dump] %u %03x %08x\n", st, o, rd32(0x203362d0 + o));
}

static uint32_t near_step, near_past = 8;                /* NFSPC_NFS1_NEAR_FINISH */
static void near_finish(uint32_t step) {
    uint32_t car = rd32(G_CARS + 4 * rd32(G_PLAYER)), line = rd32(G_FINISH);
    uint32_t node = line - 40 + (step - near_step) / 2;     /* a node every second step: about 100 m/s */
    if (step >= near_step && node <= line + near_past) {
        uint32_t a = rd32(G_NODES) + 36 * node + 8;
        for (uint32_t i = 0; i < 3; i++) wr32(car + 4 * i, rd32(a + 4 * i));
        wr32(car + 0x48, node);
        double x = (int32_t)(rd32(a + 36) - rd32(a)), z = (int32_t)(rd32(a + 44) - rd32(a + 8)), v = 50 * 65536 / hypot(x, z);
        wr32(car + 0x54, (uint32_t)(int32_t)(-x * v));      /* 50 m/s along the road: it coasts on behind the line */
        wr32(car + 0x5c, (uint32_t)(int32_t)(z * v));
        if (step == near_step) x86_log("[nfs1] test: the player's car is put at node %u, the finish line is at %u\n", node, line);
    }
    if (step >= near_step && step % 10 == 0) x86_log("[nfs1] test: step %u, player at node %u\n", step, rd32(car + 0x48));
}

/* 0x45597c(eax = step): one simulation step; the test log (NFSPC_FPS60_SIMLOG) is written here, at exact steps. Note
 * for tests: the game reads the pad once a frame (joyGetPosEx before the frame's steps), so a scripted race with
 * changing input depends on how many steps each frame runs; compare modes with constant input. */
void orig_f_0045597c(X86 *c);
void f_0045597c(X86 *c) {
    if (simlog) sim_log(c->r[EAX]);
    if (near_step) near_finish(c->r[EAX]);
    orig_f_0045597c(c);
}

/* ---- the race frame */
static int valid, level = -1, fit_run, hold;
static uint32_t last_step;
static uint64_t step_t;                  /* when this step became due (the steps' own clock, not when it was drawn) */

static void test_aids(void) {
    static uint32_t dstep; static char dpre[256]; static int init;   /* test: NFSPC_FPS60_RAWDUMP=step:prefix */
    if (!init) { init = 1; const char *e = getenv("NFSPC_FPS60_RAWDUMP"); if (e) sscanf(e, "%u:%255s", &dstep, dpre); }
    uint32_t st = rd32(G_STEP);
    if (dpre[0] && st >= dstep && st < dstep + 6) {
        char fn[300]; snprintf(fn, sizeof fn, "%s_%u.bin", dpre, st);
        FILE *o = fopen(fn, "wb");
        if (o) {
            uint32_t hdr[4] = { 0x4ad000, 0x531000, 0x20000000, x86_mem_top() };
            fwrite(hdr, 4, 4, o);
            fwrite(M + hdr[0], 1, hdr[1] - hdr[0], o); fwrite(M + hdr[2], 1, hdr[3] - hdr[2], o);
            fclose(o);
        }
    }
}

/* can k + 1 pictures follow the game's own drawing in one step */
static int fits(int lv, uint64_t late) {
    if (!lv) return 1;
    int k = lv == 2 ? 3 : 1;
    return late + est_hid + (uint64_t)(k + 1) * est_pic + 2000000 < STEP_NS;
}

int nfs1_fps60_frame(X86 *c) {
    int mode = want_mode;
    if (rd32(G_STEP)) host_test_race_time(rd32(G_STEP) * 0.03);   /* test scripts: R<seconds> steps (host.cpp) */
    test_aids();
    if (!mode) { valid = 0; level = -1; return 0; }
    uint64_t t0 = host_ticks_ns();
    uint32_t s = rd32(G_STEP);
    int consecutive = valid && s == last_step + 1;
    /* the steps' clock: 30 ms after the last step, pulled a sixteenth of the way towards when the step was actually
     * drawn (the timer's steps are a little longer than 30 ms; a rigid grid drifts); a step drawn early, or one after a
     * restart or a stall, sets it */
    uint64_t pred = step_t + STEP_NS;
    step_t = consecutive && pred <= t0 && t0 < pred + STEP_NS ? pred + (t0 - pred) / 16 : t0;
    pose[0] = pose[1];
    take_poses(&pose[1]);
    last_step = s;
    valid = 1;
    uint64_t late = t0 - step_t;
    if (level < 0) { level = 0; fit_run = 0; hold = HOLD_STEPS; }
    /* the level (0: this step's picture, 1: 60, 2: 120): down at once when it does not fit, up when it has fitted
     * for a second */
    if (force) level = mode;
    else {
        if (!fits(level, late)) { while (level > 0 && !fits(level, late)) level--; hold = HOLD_STEPS; fit_run = 0; }
        else if (level < mode) {
            if (fits(level + 1, late)) fit_run++; else fit_run = 0;
            if (hold > 0) hold--;
            else if (fit_run >= HOLD_STEPS) { level++; fit_run = 0; hold = HOLD_STEPS; }
        }
    }
    int lv = consecutive ? level : 0;
    st_level[lv]++; st_restart += !consecutive;
    memcpy(entry_regs, c->r, sizeof entry_regs);
    if (!lv) {                                           /* the step as the game draws it */
        uint64_t r0 = host_ticks_ns();
        counting = 0;
        nfs1_race_render(c, 1);
        est_hid = (est_hid * 7 + (host_ticks_ns() - r0)) / 8;
        presented();
        stats();
        return 1;
    }
    judge();
    st_cut += cut;
    ranges();
    save(pre);
    uint64_t r0 = host_ticks_ns();
    counting = 1; drawn_mask = 0; nfs1_polygons = 0;
    nfs1_race_render(c, 0);                              /* the step's own drawing, not shown */
    counting = 0;
    step_mask = drawn_mask; step_polys = nfs1_polygons;
    est_hid = (est_hid * 7 + (host_ticks_ns() - r0)) / 8;
    save(post);
    uint32_t regs[8];
    memcpy(regs, c->r, sizeof regs);
    int k = lv == 2 ? 3 : 1;
    uint64_t slot = STEP_NS / (uint64_t)(k + 1), deadline = step_t + STEP_NS - 1000000;
    for (int i = 1; i <= k + 1; i++) {
        uint64_t now = host_ticks_ns(), due = step_t + (uint64_t)(i - 1) * slot + est_hid;
        if (!force) {
            if (now + est_pic > deadline) break;         /* no time left: the next step's pictures come */
            if (due > now) win32_unlocked_sleep_ns(due - now);
        }
        double t = fixed_q16 >= 0 ? fixed_q16 / 65536.0 : (double)i / (k + 1);
        r0 = host_ticks_ns();
        picture(c, t);
        memcpy(c->r, regs, sizeof regs);
        est_pic = (est_pic * 7 + (host_ticks_ns() - r0)) / 8;
        presented();
        st_pics++;
    }
    stats();
    return 1;
}

/* ---- settings: a row on the overlay's Graphics page (settings.ini), NFSPC_FPS60 overrides at start */
static const char *const fps_choices[] = { "Original (33 fps)", "60 fps (experimental)", "120 fps (experimental)" };
static const char *const fps_values[] = { "33", "60", "120" };
static void apply_fps(int choice, int at_start) {
    if (at_start && getenv("NFSPC_FPS60")) return;
    want_mode = choice < 0 ? 0 : choice > 2 ? 2 : choice;
}

void nfs1_fps60_setup(void) {
    const char *e = getenv("NFSPC_FPS60");
    if (e) want_mode = atoi(e) < 0 ? 0 : atoi(e) > 2 ? 2 : atoi(e);
    if ((e = getenv("NFSPC_FPS60_ALPHA"))) fixed_q16 = (int)(atof(e) * 65536.0);
    simlog = getenv("NFSPC_FPS60_SIMLOG") != 0;
    if ((e = getenv("NFSPC_NFS1_NEAR_FINISH"))) sscanf(e, "%u:%u", &near_step, &near_past);
    force = getenv("NFSPC_FPS60_FORCE") != 0;
    nocheck = getenv("NFSPC_FPS60_NOCHECK") != 0;
    trace = getenv("NFSPC_FPS60_TRACE") ? atoi(getenv("NFSPC_FPS60_TRACE")) : 0;
    static const OverlayRow row = {
        .section = OV_GRAPHICS, .group = "Races", .label = "Frame Rate",
        .what = "60 and 120 fps draw pictures between the race's 33 steps a second, with the cars and the camera moved between the last two.",
        .see = "Smoother movement in races; menus and movies stay as they are.",
        .risk = "Experimental: pacing can be uneven, and the picture is one step (30 ms) later. Original is the tested mode.",
        .choices = fps_choices, .n = 3, .def = 0, .key = PC_VAR("RACE_FPS"), .values = fps_values, .apply = apply_fps
    };
    host_add_row(&row);
}
