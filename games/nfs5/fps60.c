/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS Porsche Unleashed: races at 60 or 120 pictures a second. The race keeps its fixed steps: each race frame (the loop
 * in 0x4152e0) runs the steps (0x414ff0) up to the step target (D_TARGET, from the 64 Hz timer: 32 steps a second,
 * counted in D_STEP), then draws one race picture (A_RACE_PICTURE); until the next step it draws the same state again.
 * So the cars and the camera move 32 times a second.
 *
 * With this on, the picture of a new step N is drawn as the game does but not shown (glide_hide). Then k + 1 pictures
 * are drawn over the step (k = 1 at 60 fps, 3 at 120 fps), picture j at time j / (k + 1) of the step, with the
 * transforms at t = j / (k + 1) between step N-1 and step N (one step, 31 ms, of delay). Only transforms are
 * interpolated, as whole groups:
 *   - each car (the pointers at D_CARS, up to a null; 0x1244 bytes each, position +0x330): every rotation in the record
 *     (9 floats, orthonormal at both steps: slerp) and every position in it (3 floats within NEAR_R of the car at both
 *     steps, not of unit length: linear), so the body, the wheels and the car's other copies move together;
 *   - the camera: the main view ([[D_VIEWS] + 4]: position +0x34, rotation +0x40 and the copies derived from them:
 *     -(R . p) +0x64 and +0xdc, the transposed rotation +0x70, +0x94, +0xb8, R +0xe8, p +0x10c). Each picture sets it
 *     from the camera (A_VIEW_FROM_CAMERA); an in-between picture gets the blend of the two steps' views there. Each copy
 *     is written only if it held its derived value at the step (checked per step).
 * Everything else stays at step N: the world, the HUD, particles and every discrete field.
 * Cuts: a change of the camera mode (D_CAMS + 0xbc, the C key), a camera that moved more than CUT_MOVE units or turned
 * more than 60 degrees, or whose offset from the player's car changed by more than CUT_REL units in a step: step N's
 * own picture is shown. A car that jumped (a reset) is shown at step N.
 *
 * Confidence check: each in-between picture is checked at its swap (glide_frame_check) against the real pictures of steps
 * N-1 and N (its triangle count lies between theirs, with a margin), else it is dropped and the next second shows the
 * real step pictures (Original). Pacing: when the game's picture and k + 1 in-between pictures do not fit in 90 % of a
 * step, Original for at least a second.
 * Pause: when the steps stand for more than three step lengths (the pause menu, Esc), the game draws its own pictures
 * (the menu is drawn by them) until the steps move again; then blending starts afresh.
 *
 * After each picture the cars' records and the main view get their step-N values back whole, so the steps never see a
 * blended value. The rest of what a picture writes stays, as when the game draws the same step many times at Original
 * (its own loop does): NFS4's way of writing back every changed page after each picture broke the game here (its pool
 * allocator 0x59eeb0 takes pages from the runtime's heap during a picture; written back, the guest's lists no longer
 * matched the heap and a later picture divided by zero at 0x59ef60, 2026-12-09).
 *
 * Tests: NFSPC_FPS60=0|1|2 (Original, 60, 120), NFSPC_FPS60_ALPHA=<0..1> (every in-between picture at that t),
 * NFSPC_FPS60_TRACE=1 (statistics every 300 steps; 2: the swap's place in the picture call, once),
 * NFSPC_FPS60_CHECK=1 (after each picture the cars hold step N's values again; logged when not),
 * NFSPC_FPS60_FORCE=1 (no hold for the cost: headless runs draw on the CPU, far slower than the GPU path). */
#include "../../runtime/win32/win32.h"
#include "../../runtime/host/host.h"
#include "../../runtime/glide/glide.h"
#include "addr.h"

#include <math.h>
#include <signal.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int nfs5_in_race;                 /* simtest.c: inside the race function */
extern void ORIG(A_RACE_PICTURE)(X86 *c);

enum {
    R0_LO = D_DATA_LO, R0_HI = D_DATA_HI,  /* the data section and .bss */
    R1_LO = 0x20000000,                  /* the runtime's heap */
    STEP_NS = 31250000,                  /* one step: 1/32 s */
    CAR_LEN = 0x1244, CAR_POS = 0x330, MAX_CARS = 8,
    NEAR_R = 8,                          /* a car's positions (body, wheels): this close to the car (game units) */
    MAX_GROUPS = MAX_CARS, MAX_ITEMS = 96,
    CUT_MOVE = 20,                       /* a cut: the camera moved more in one step (game units) */
    CUT_REL = 3,                         /* or its offset from the player's car changed by more */
    HOLD_TICKS = 32,                     /* hysteresis: about a second */
    V_POS = 0x34, V_ROT = 0x40, V_LEN = 0x118,
};

static volatile int want_mode;           /* 0 Original, 1 60 fps, 2 120 fps */
static int fixed_q16 = -1, trace, check, force;

/* ---- the picture call: NFS5's picture swaps at its end (what it draws is shown, hidden or checked by its own swap) */
enum { PIC_REAL, PIC_REAL_HIDDEN, PIC_BLENDED };
static unsigned tris_prev, tris_cur;     /* the real pictures of steps N-1 and N */
static int frame_check(void);
static uint64_t swap_ns;
static int swap_seen(void) { swap_ns = host_ticks_ns(); return 1; }
static volatile int drawing = -1;        /* the picture being drawn (NFSPC_FPS60_CHECK: named at a crash) */
static void on_abort(int sig) {
    static const char *const names[] = { "the game's", "the step's hidden", "an in-between" };
    char b[96];
    int n = snprintf(b, sizeof b, "[fps60] stopped in %s picture\n", drawing < 0 ? "no" : names[drawing]);
    write(2, b, (size_t)n);
    signal(sig, SIG_DFL);
    raise(sig);
}
static void race_render(X86 *c, int kind) {
    drawing = kind;
    if (trace == 2) {                    /* where the swap is in the call (once) */
        static int once;
        if (!once++) {
            glide_frame_check = swap_seen;
            uint64_t t0 = host_ticks_ns();
            ORIG(A_RACE_PICTURE)(c);
            uint64_t t1 = host_ticks_ns();
            glide_frame_check = NULL;
            x86_log("[fps60] picture call %.3f ms, its swap at %.3f ms\n", (t1 - t0) / 1e6, swap_ns ? (swap_ns - t0) / 1e6 : -1.0);
            return;
        }
    }
    glide_hide = kind == PIC_REAL_HIDDEN;
    glide_frame_check = kind == PIC_BLENDED ? frame_check : NULL;
    ORIG(A_RACE_PICTURE)(c);
    glide_hide = 0;
    glide_frame_check = NULL;
    if (kind != PIC_BLENDED) { tris_prev = tris_cur; tris_cur = glide_stats.tris; }
    drawing = -1;
}

/* ---- groups: a car record, copied at the last two steps */
typedef struct { uint16_t off; uint8_t kind; } Item;   /* kind 0: a position (3 floats), 1: a rotation (3 x 3 floats) */
typedef struct {
    uint32_t base;
    int have, ok;                        /* have: prev is the step before (same record) */
    Item it[MAX_ITEMS];
    int nit;
    uint8_t prev[CAR_LEN], cur[CAR_LEN];
    uint8_t saved[CAR_LEN];              /* the record before a picture, put back whole after it */
} Group;
static Group grp[MAX_GROUPS];
static int ngrp;

static int in_mem(uint32_t a, uint32_t n) {
    return (a >= R0_LO && a + n <= R0_HI) || (a >= R1_LO && a + n <= x86_mem_top());
}
static float fget(const uint8_t *p, uint32_t o) { float v; memcpy(&v, p + o, 4); return v; }
static int finite_f(float v) { return v == v && v > -1e7f && v < 1e7f; }

/* a rotation: rows of length 1, at right angles, determinant +1 */
static int rotation(const uint8_t *p) {
    float m[9];
    memcpy(m, p, 36);
    for (int i = 0; i < 9; i++) if (!finite_f(m[i])) return 0;
    for (int i = 0; i < 3; i++) {
        float n = m[3 * i] * m[3 * i] + m[3 * i + 1] * m[3 * i + 1] + m[3 * i + 2] * m[3 * i + 2];
        if (fabsf(n - 1) > 4e-3f) return 0;
        for (int j = i + 1; j < 3; j++)
            if (fabsf(m[3 * i] * m[3 * j] + m[3 * i + 1] * m[3 * j + 1] + m[3 * i + 2] * m[3 * j + 2]) > 4e-3f) return 0;
    }
    float det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
    return det > 0.99f && det < 1.01f;
}
static float rot_cos(const uint8_t *a, const uint8_t *b) {   /* cos of the angle between two rotations */
    float tr = 0;
    for (int i = 0; i < 9; i++) tr += fget(a, 4u * i) * fget(b, 4u * i);
    return (tr - 1) / 2;
}

static unsigned n_cut, n_car_skip;
static void groups_take(int consecutive) {
    int n = 0;
    for (int k = 0; k < MAX_CARS; k++) {
        uint32_t p = rd32(D_CARS + 4u * (uint32_t)k);
        if (!p || !in_mem(p, CAR_LEN)) break;
        float x = fget(M + p, CAR_POS), y = fget(M + p, CAR_POS + 4), z = fget(M + p, CAR_POS + 8);
        if (!finite_f(x) || !finite_f(y) || !finite_f(z) || (x == 0 && y == 0 && z == 0)) break;
        if (grp[n].base != p) grp[n].have = 0, grp[n].base = p;
        n++;
    }
    for (int i = n; i < ngrp; i++) grp[i].have = 0, grp[i].base = 0;
    ngrp = n;
    for (int i = 0; i < ngrp; i++) {
        Group *g = &grp[i];
        int had = g->have && consecutive;
        memcpy(g->prev, g->cur, CAR_LEN);
        memcpy(g->cur, M + g->base, CAR_LEN);
        g->have = 1;
        g->nit = 0;
        g->ok = 0;
        if (!had) continue;
        uint8_t used[CAR_LEN / 4] = { 0 };
        int jump = 0;
        for (uint32_t o = 0; o + 36 <= CAR_LEN && g->nit < MAX_ITEMS; o += 4) {   /* rotations */
            if (!rotation(g->prev + o) || !rotation(g->cur + o)) continue;
            for (int w = 0; w < 9; w++) used[o / 4 + w] = 1;
            if (memcmp(g->prev + o, g->cur + o, 36)) {
                if (rot_cos(g->prev + o, g->cur + o) < 0.5f) jump = 1;
                g->it[g->nit++] = (Item){ (uint16_t)o, 1 };
            }
            o += 32;
        }
        float pr[3], cr[3], d2 = 0;
        for (int a = 0; a < 3; a++) pr[a] = fget(g->prev, CAR_POS + 4u * a), cr[a] = fget(g->cur, CAR_POS + 4u * a);
        for (int a = 0; a < 3; a++) d2 += (cr[a] - pr[a]) * (cr[a] - pr[a]);
        if (d2 > (float)CUT_MOVE * CUT_MOVE) jump = 1;
        if (!used[CAR_POS / 4] && !used[CAR_POS / 4 + 1] && !used[CAR_POS / 4 + 2] && memcmp(g->prev + CAR_POS, g->cur + CAR_POS, 12)) {
            for (int w = 0; w < 3; w++) used[CAR_POS / 4 + w] = 1;
            g->it[g->nit++] = (Item){ (uint16_t)CAR_POS, 0 };
        }
        /* other positions: windows of 3 near the car at both steps, never one that starts on an unchanged word while
         * the word after it changed (a window shifted by one) and never a unit vector (a direction) */
        for (uint32_t o = 0; o + 12 <= CAR_LEN && g->nit < MAX_ITEMS; o += 4) {
            if (used[o / 4] || used[o / 4 + 1] || used[o / 4 + 2] || !memcmp(g->prev + o, g->cur + o, 12)) continue;
            if (!memcmp(g->prev + o, g->cur + o, 4) && o + 16 <= CAR_LEN && memcmp(g->prev + o + 12, g->cur + o + 12, 4)) continue;
            float dp = 0, dc = 0, lp = 0, lc = 0;
            int finite = 1;
            for (int a = 0; a < 3; a++) {
                float p = fget(g->prev, o + 4u * a), c = fget(g->cur, o + 4u * a);
                finite &= finite_f(p) && finite_f(c);
                dp += (p - pr[a]) * (p - pr[a]); dc += (c - cr[a]) * (c - cr[a]);
                lp += p * p; lc += c * c;
            }
            if (!finite || dp > NEAR_R * NEAR_R || dc > NEAR_R * NEAR_R) continue;
            if (fabsf(lp - 1) < 0.01f && fabsf(lc - 1) < 0.01f) continue;
            for (int w = 0; w < 3; w++) used[o / 4 + w] = 1;
            g->it[g->nit++] = (Item){ (uint16_t)o, 0 };
            o += 8;
        }
        if (jump) { n_car_skip++; continue; }
        g->ok = g->nit > 0;
    }
}

/* ---- blending: positions linear, rotations by quaternion slerp */
static void m2q(const float *m, float *q) {   /* row-major rotation -> quaternion w, x, y, z */
    float t = m[0] + m[4] + m[8];
    if (t > 0) {
        float s = sqrtf(t + 1) * 2;
        q[0] = s / 4; q[1] = (m[7] - m[5]) / s; q[2] = (m[2] - m[6]) / s; q[3] = (m[3] - m[1]) / s;
    } else if (m[0] > m[4] && m[0] > m[8]) {
        float s = sqrtf(1 + m[0] - m[4] - m[8]) * 2;
        q[0] = (m[7] - m[5]) / s; q[1] = s / 4; q[2] = (m[1] + m[3]) / s; q[3] = (m[2] + m[6]) / s;
    } else if (m[4] > m[8]) {
        float s = sqrtf(1 + m[4] - m[0] - m[8]) * 2;
        q[0] = (m[2] - m[6]) / s; q[1] = (m[1] + m[3]) / s; q[2] = s / 4; q[3] = (m[5] + m[7]) / s;
    } else {
        float s = sqrtf(1 + m[8] - m[0] - m[4]) * 2;
        q[0] = (m[3] - m[1]) / s; q[1] = (m[2] + m[6]) / s; q[2] = (m[5] + m[7]) / s; q[3] = s / 4;
    }
}
static void q2m(const float *q, float *m) {
    float w = q[0], x = q[1], y = q[2], z = q[3];
    m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y - w * z);     m[2] = 2 * (x * z + w * y);
    m[3] = 2 * (x * y + w * z);     m[4] = 1 - 2 * (x * x + z * z); m[5] = 2 * (y * z - w * x);
    m[6] = 2 * (x * z - w * y);     m[7] = 2 * (y * z + w * x);     m[8] = 1 - 2 * (x * x + y * y);
}
static void slerp_rot(const uint8_t *a, const uint8_t *b, float t, float *out) {
    float ma[9], mb[9], qa[4], qb[4], q[4];
    memcpy(ma, a, 36); memcpy(mb, b, 36);
    m2q(ma, qa); m2q(mb, qb);
    float d = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
    if (d < 0) { d = -d; for (int i = 0; i < 4; i++) qb[i] = -qb[i]; }
    float wa = 1 - t, wb = t;
    if (d < 0.9995f) {
        float th = acosf(d), s = sinf(th);
        wa = sinf((1 - t) * th) / s; wb = sinf(t * th) / s;
    }
    float n = 0;
    for (int i = 0; i < 4; i++) { q[i] = wa * qa[i] + wb * qb[i]; n += q[i] * q[i]; }
    n = 1 / sqrtf(n);
    for (int i = 0; i < 4; i++) q[i] *= n;
    q2m(q, out);
}

static unsigned n_live;                  /* items left alone: the word changed since the step (another thread) */
static void write_groups(int q16) {
    float t = (float)q16 / 65536.0f;
    for (int i = 0; i < ngrp; i++) {
        Group *g = &grp[i];
        memcpy(g->saved, M + g->base, CAR_LEN);
        if (!g->ok) continue;
        for (int k = 0; k < g->nit; k++) {
            const Item *e = &g->it[k];
            int n = e->kind ? 9 : 3;
            uint32_t a = g->base + e->off;
            if (memcmp(M + a, g->cur + e->off, 4u * n)) { n_live++; continue; }
            float v[9];
            if (e->kind) slerp_rot(g->prev + e->off, g->cur + e->off, t, v);
            else for (int w = 0; w < 3; w++) {
                float p = fget(g->prev, e->off + 4u * w), c = fget(g->cur, e->off + 4u * w);
                v[w] = p + (c - p) * t;
            }
            memcpy(M + a, v, 4u * n);
        }
    }
}
static void undo_groups(void) {
    for (int i = 0; i < ngrp; i++) memcpy(M + grp[i].base, grp[i].saved, CAR_LEN);
}

/* ---- the camera: the main view, written by the steps (the game itself places it between its 16 Hz camera updates) */
enum { VC_TRANS1, VC_ROTT1, VC_ROTT2, VC_ROTT3, VC_TRANS2, VC_ROT2, VC_POS2, NVC };
static const uint16_t vc_off[NVC] = { 0x64, 0x70, 0x94, 0xb8, 0xdc, 0xe8, 0x10c };
typedef struct { uint32_t view, mode; int ok; uint8_t pos[12], rot[36]; float rel[3]; unsigned copies; } ViewCam;
static ViewCam vprev, vcur;
static uint8_t vsaved[V_LEN];
static unsigned vc_missing;              /* trace: steps where a copy did not hold its derived value */

static void derive(const float *p, const float *r, float *tr, float *rt) {
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) rt[3 * j + i] = r[3 * i + j];
        tr[i] = -(r[3 * i] * p[0] + r[3 * i + 1] * p[1] + r[3 * i + 2] * p[2]);
    }
}
static int near_f(const uint8_t *a, const float *b, int n) {
    for (int i = 0; i < n; i++) if (fabsf(fget(a, 4u * i) - b[i]) > 1e-2f * (1 + fabsf(b[i]))) return 0;
    return 1;
}
static void view_take(void) {
    vprev = vcur;
    memset(&vcur, 0, sizeof vcur);
    uint32_t vs = rd32(D_VIEWS), v = vs && in_mem(vs, 8) ? rd32(vs + 4) : 0;
    if (!v || !in_mem(v, V_LEN)) return;
    vcur.view = v;
    vcur.mode = rd32(D_CAMS + 0xbc);
    memcpy(vcur.pos, M + v + V_POS, 12);
    memcpy(vcur.rot, M + v + V_ROT, 36);
    if (!rotation(vcur.rot)) return;
    float p[3], r[9], tr[3], rt[9];
    memcpy(p, vcur.pos, 12); memcpy(r, vcur.rot, 36);
    derive(p, r, tr, rt);
    const float *want[NVC] = { tr, rt, rt, rt, tr, r, p };
    const int n[NVC] = { 3, 9, 9, 9, 3, 9, 3 };
    for (int k = 0; k < NVC; k++) if (near_f(M + v + vc_off[k], want[k], n[k])) vcur.copies |= 1u << k;
    if (vcur.copies != (1u << NVC) - 1) vc_missing++;
    uint32_t car = rd32(D_CAMS);
    for (int w = 0; w < 3; w++) vcur.rel[w] = p[w] - (car && in_mem(car, CAR_LEN) ? fget(M + car, CAR_POS + 4u * w) : 0);
    vcur.ok = 1;
}
static float rel_max;
static int view_jumped(void) {
    if (!vprev.ok || !vcur.ok || vprev.view != vcur.view || vprev.mode != vcur.mode) return 1;
    float d2 = 0, r2 = 0;
    for (int w = 0; w < 3; w++) {
        float d = fget(vcur.pos, 4u * w) - fget(vprev.pos, 4u * w), r = vcur.rel[w] - vprev.rel[w];
        d2 += d * d; r2 += r * r;
    }
    if (d2 > (float)CUT_MOVE * CUT_MOVE || r2 > (float)CUT_REL * CUT_REL || rot_cos(vprev.rot, vcur.rot) < 0.5f) return 1;
    if (r2 > rel_max * rel_max) rel_max = sqrtf(r2);
    return 0;
}
static int cam_q16 = -1;                 /* an in-between picture's t while it is drawn (the view is blended) */
static void write_view(int q16) {
    uint32_t v = vcur.view;
    float t = (float)q16 / 65536.0f, p[3], r[9], tr[3], rt[9];
    for (int w = 0; w < 3; w++) { float x = fget(vprev.pos, 4u * w), y = fget(vcur.pos, 4u * w); p[w] = x + (y - x) * t; }
    slerp_rot(vprev.rot, vcur.rot, t, r);
    derive(p, r, tr, rt);
    memcpy(M + v + V_POS, p, 12);
    memcpy(M + v + V_ROT, r, 36);
    const float *src[NVC] = { tr, rt, rt, rt, tr, r, p };
    const int n[NVC] = { 3, 9, 9, 9, 3, 9, 3 };
    for (int k = 0; k < NVC; k++) if (vcur.copies & (1u << k)) memcpy(M + v + vc_off[k], src[k], 4u * n[k]);
}
/* the picture sets the main view from the camera (0x464f80 through A_VIEW_FROM_CAMERA, argument: view + 0x2c) before
 * it draws: in an in-between picture the blended view replaces it there */
extern void ORIG(A_VIEW_FROM_CAMERA)(X86 *c);
static unsigned n_view_set;
void HOOK(A_VIEW_FROM_CAMERA)(X86 *c) {
    uint32_t view = rd32(c->r[ESP] + 4) - 0x2c;
    ORIG(A_VIEW_FROM_CAMERA)(c);
    if (cam_q16 >= 0 && view == vcur.view) { write_view(cam_q16); n_view_set++; }
}
static void undo_view(void) { memcpy(M + vcur.view, vsaved, V_LEN); }


/* ---- the confidence check: the in-between picture's triangles against the real pictures of the two steps */
static int pic_failed;
static unsigned n_failed, n_pics;
static int frame_check(void) {
    unsigned t = glide_stats.tris, lo = tris_prev < tris_cur ? tris_prev : tris_cur, hi = tris_prev ^ tris_cur ^ lo;
    if (t + t / 8 + 40 >= lo && t <= hi + hi / 8 + 40) return 1;
    pic_failed = 1;
    if (trace && n_failed < 20)
        x86_log("[fps60] picture dropped: %u triangles, the steps' pictures %u and %u\n", t, tris_prev, tris_cur);
    n_failed++;
    return 0;
}

static uint32_t entry_regs[8];           /* the registers at the game's call (ecx: the picture's object) */
static uint32_t post_regs[8];            /* the registers after the game's own picture of this step */
static uint64_t pic_ns = 4000000;        /* an in-between picture's cost (average) */
static int view_ok;                      /* the camera is blended this step */
static void blended_picture(X86 *c, int q16) {
    uint64_t t0 = host_ticks_ns();
    x86_hold_callbacks_begin();          /* the sound mixer and the timer must not see blended values */
    x86_hold_threads = 1;                /* nor the game's other threads */
    write_groups(q16);
    if (view_ok) { memcpy(vsaved, M + vcur.view, V_LEN); cam_q16 = q16; }
    uint32_t regs[8];
    memcpy(regs, c->r, sizeof regs);
    memcpy(c->r, entry_regs, sizeof regs);   /* as at the game's call (its return address is still on the stack) */
    unsigned set0 = n_view_set;
    race_render(c, PIC_BLENDED);
    cam_q16 = -1;
    if (check && view_ok && n_view_set == set0) {   /* the picture did not set its view through the hook */
        static unsigned vbad;
        if (vbad++ < 10) x86_log("[fps60] check: an in-between picture without its view set (view %08x)\n", vcur.view);
    }
    memcpy(c->r, regs, sizeof regs);
    if (view_ok) undo_view();
    undo_groups();
    n_pics++;
    if (check) {
        static unsigned bad;
        for (int i = 0; i < ngrp; i++) {
            const Group *g = &grp[i];
            if (memcmp(M + g->base, g->cur, CAR_LEN) && bad++ < 20) {
                uint32_t o = 0;
                while (o < CAR_LEN && !memcmp(M + g->base + o, g->cur + o, 4)) o += 4;
                x86_log("[fps60] check: car %08x differs from its step after the picture at +%x: %08x, the step's %08x\n", g->base, o,
                        rd32(g->base + o), *(const uint32_t *)(g->cur + o));
            }
        }
        if (n_pics % 2000 == 0) x86_log("[fps60] check: %u pictures, %u cars not put back\n", n_pics, bad);
    }
    x86_hold_threads = 0;
    x86_hold_callbacks = 0;
    pic_ns = (pic_ns * 7 + (host_ticks_ns() - t0)) / 8;
}

/* ---- the race frame's picture call */
static int valid, blending, done;        /* done: this step's pictures are drawn */
static uint32_t last_step;
static uint64_t step_t, span_ns = STEP_NS, hid_ns;
static int hold;                         /* steps left at Original (hysteresis) */
static unsigned n_steps, n_blend, n_hold, n_late, n_items;

static void stats(void) {
    if (!trace || ++n_steps < 100) return;
    x86_log("[nfs5] 60 fps: %u of 100 steps blended (%u held at Original), %.2f pictures a step, %u items, %u cuts, "
            "%u cars not blended (jumped), %u pictures dropped, %u late, camera offset change up to %.2f, view copies "
            "missing in %u steps, picture %.2f ms, the game's %.2f ms, %u live\n",
            n_blend, n_hold, n_pics / 100.0, n_items / (n_blend ? n_blend : 1), n_cut, n_car_skip, n_failed, n_late,
            rel_max, vc_missing, pic_ns / 1e6, hid_ns / 1e6, n_live);
    rel_max = 0;
    n_steps = n_blend = n_hold = n_pics = n_items = n_cut = n_car_skip = n_failed = n_late = n_live = vc_missing = 0;
}

/* the k + 1 pictures of this step, each at its time; one whose time has passed is skipped; a new step ends them */
static void pictures(X86 *c, int k) {
    for (int j = 0; j <= k; j++) {
        uint64_t due = step_t + span_ns * (uint64_t)j / (uint64_t)(k + 1);
        uint64_t next = step_t + span_ns * (uint64_t)(j + 1) / (uint64_t)(k + 1);
        for (;;) {
            uint64_t now = host_ticks_ns();
            if (now >= due) break;
            win32_unlocked_sleep_ns(due - now < 1000000 ? due - now : 1000000);
        }
        if (j < k && host_ticks_ns() >= next) { n_late++; continue; }
        int q16 = fixed_q16 >= 0 ? fixed_q16 : (int)(65536 * j / (k + 1));
        blended_picture(c, q16);
        memcpy(c->r, post_regs, sizeof post_regs);
        if (pic_failed) { hold = HOLD_TICKS; break; }
    }
}

static int fps60_frame(X86 *c) {
    int mode = want_mode;
    if (!mode) { valid = 0; return 0; }
    int k = mode == 2 ? 3 : 1;
    uint64_t t0 = host_ticks_ns();
    uint32_t s = rd32(D_STEP);
    if (valid && s == last_step) {                    /* the same step again */
        if (!blending) return 0;                      /* Original: the game draws the same state again */
        /* the race stands (the pause, its menu): the steps stopped for more than three step lengths; the game draws its
         * own pictures (the pause menu is drawn by them) until the steps move again, then blending starts afresh */
        if (t0 - step_t > 3 * (uint64_t)STEP_NS) {
            valid = 0;
            blending = 0;
            if (trace) x86_log("[nfs5] 60 fps: step %u stands; the game draws its own pictures\n", s);
            return 0;
        }
        if (done) {                                   /* this step's pictures are shown: wait for the next step */
            uint64_t end = step_t + span_ns;
            if (end > t0) win32_unlocked_sleep_ns(end - t0 < 1000000 ? end - t0 : 1000000);
        }
        c->r[ESP] += 4;                               /* as the game's function returns (thiscall, no arguments) */
        return 1;
    }
    int consecutive = valid && s > last_step && s - last_step <= 4;
    /* the step's time: when this picture call first sees it, but never earlier than one step after the last (a frame
     * that ran late catches up) */
    uint64_t due = consecutive && step_t + span_ns > t0 - STEP_NS / 2 && step_t + span_ns <= t0 ? step_t + span_ns : t0;
    span_ns = (uint64_t)STEP_NS * (consecutive ? s - last_step : 1);
    step_t = due;
    last_step = s;
    valid = 1;
    done = 0;
    if (hold > 0) hold--;
    if (!force && hid_ns + (uint64_t)(k + 1) * pic_ns >= (uint64_t)STEP_NS * 9 / 10) hold = HOLD_TICKS;
    blending = consecutive && hold == 0;
    memcpy(entry_regs, c->r, sizeof entry_regs);
    uint64_t r0 = host_ticks_ns();
    race_render(c, blending ? PIC_REAL_HIDDEN : PIC_REAL);
    hid_ns = (hid_ns * 7 + (host_ticks_ns() - r0)) / 8;
    groups_take(consecutive);
    view_take();
    int cut = view_jumped();
    view_ok = !cut;
    n_cut += cut && consecutive;
    if (pic_failed) hold = HOLD_TICKS, pic_failed = 0;
    if (blending && cut) {
        /* a cut: this step's own picture would have been shown; it was drawn hidden, so it is drawn again, shown */
        blending = 0;
        memcpy(c->r, entry_regs, sizeof entry_regs);
        race_render(c, PIC_REAL);
    }
    if (!blending) { n_hold += hold > 0; stats(); return 1; }
    n_blend++;
    for (int i = 0; i < ngrp; i++) if (grp[i].ok) n_items += (unsigned)grp[i].nit;
    memcpy(post_regs, c->r, sizeof post_regs);
    pic_failed = 0;
    pictures(c, k);
    done = 1;
    stats();
    return 1;
}

void HOOK(A_RACE_PICTURE)(X86 *c) {      /* one race picture (ecx: the frame's picture object) */
    if (nfs5_in_race && fps60_frame(c)) return;
    race_render(c, PIC_REAL);
}

/* ---- settings: a row on the overlay's Graphics page (settings.ini), NFSPC_FPS60 overrides at start */
static const char *const fps_choices[] = { "Original (32 fps motion)", "60 fps (experimental)", "120 fps (experimental)" };
static const char *const fps_values[] = { "32", "60", "120" };
static void apply_fps(int choice, int at_start) {
    if (at_start && getenv("NFSPC_FPS60")) return;
    want_mode = choice < 0 ? 0 : choice > 2 ? 2 : choice;
}

void nfs5_fps60_setup(void) {
    const char *e = getenv("NFSPC_FPS60");
    if (e) want_mode = atoi(e) < 0 ? 0 : atoi(e) > 2 ? 2 : atoi(e);
    if ((e = getenv("NFSPC_FPS60_ALPHA"))) fixed_q16 = (int)(atof(e) * 65536.0);
    check = getenv("NFSPC_FPS60_CHECK") != NULL;
    if (check) signal(SIGABRT, on_abort);
    force = getenv("NFSPC_FPS60_FORCE") != NULL;
    trace = getenv("NFSPC_FPS60_TRACE") ? atoi(getenv("NFSPC_FPS60_TRACE")) : 0;
    static const OverlayOption row = {
        .page = "Graphics", .label = "Race frame rate",
        .help = "60 and 120 fps are experimental: pacing can be uneven, Original is the tested mode. Races keep the game's steps (the cars and camera move 32 times a second); 60 or 120 fps draws 2 or 4 "
                "pictures a step with the cars and the camera moved between the last two steps (31 ms of extra delay). "
                "A picture that fails its check is not shown, and a machine too slow for the rate gets Original.",
        .where = "Races; menus and movies stay as they are.",
        .choices = fps_choices, .n = 3, .def = 0, .key = "race_fps", .values = fps_values, .apply = apply_fps
    };
    host_add_option(&row);
}
