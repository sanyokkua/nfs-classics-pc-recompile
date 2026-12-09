/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS4 (High Stakes): races at 60 or 120 pictures a second. The race keeps its fixed steps: the race loop (0x518660)
 * runs the steps up to twice the game's 32 Hz tick (0x5b84ac), two steps of 1/64 s at each tick, then draws one race
 * picture (0x50e2c0); until the next tick it draws the same state again. So the cars and the camera move 32 times a
 * second.
 *
 * With this on, the picture of a new tick N is drawn as the game does but not shown (glide_hide at the swap that would
 * show it, the next call's: the picture function swaps before it draws; everything the drawing leaves behind stays). Then k + 1 pictures are drawn over the tick (k = 1 at 60 fps, 3 at 120
 * fps), picture j at time j / (k + 1) of the tick with the transforms at t = j / (k + 1) between tick N-1 and tick N
 * (one tick, 31 ms, of delay). Only transforms are interpolated, as whole groups:
 *   - each car (the pointers at D_CARS, up to a null; 0xad4 bytes each, position at +8): every rotation matrix in the record (9 floats,
 *     orthonormal at both ticks: slerp) and every position in it (3 floats within 16 units of the car at both ticks,
 *     not of unit length: linear), so the body, the wheels and the car's other copies of its position move together;
 *   - the camera: the view the 3D part draws with (D_VIEW), set whole just before the world's matrices are derived
 *     from it (0x4cb4c0); a cut (the camera moved more than 30 units or 60 degrees, or its offset from the player's car
 *     changed by more than 2 units in a tick) shows tick N's own picture.
 * Everything else stays at tick N: the world, the HUD (speed, timer, map: the real tick's values), particles and every
 * discrete field. A group is blended whole or not at all: a car that jumped (more than 30 units or 60 degrees in a
 * tick: a reset) is shown at tick N. A camera that jumped (a cut: view change, reset, replay) shows tick N's own picture
 * for that tick (no in-between pictures).
 *
 * Confidence check: each in-between picture is checked at the swap that shows it (glide_frame_check) against the real pictures of
 * ticks N-1 and N: its triangle count must lie between theirs (with a margin), else it is dropped (the picture before
 * stays on screen) and the next second shows the real tick pictures (Original). Pacing: when the pictures of a tick do
 * not fit in the tick (the game's picture plus k + 1 in-between pictures), Original for at least a second, back to the
 * chosen rate after a second in which they fit.
 *
 * After each picture the blended words get their tick-N values back, and every word of the pages that change is
 * written back to its value before the picture (the drawing's own writes from the blended values), so the steps never
 * see a trace of it: the simulation is the same as with Original.
 *
 * Tests: NFSPC_FPS60=0|1|2 (Original, 60, 120), NFSPC_FPS60_ALPHA=<0..1> (every in-between picture at that t),
 * NFSPC_FPS60_TRACE=1 (statistics every 300 ticks),
 * NFSPC_FPS60_CHECK=1 (after each picture every blended word holds tick N's value again; logged when not),
 * NFSPC_FPS60_FORCE=1 (no hold for the cost: headless runs draw on the CPU, far slower than the GPU path). */
#include "../../runtime/win32/win32.h"
#include "../../runtime/host/host.h"
#include "../../runtime/glide/glide.h"
#include "addr.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int nfs4_in_race;                 /* simtest.c: inside the race loop */
extern void ORIG(A_RACE_PICTURE)(X86 *c);
/* The race picture swaps first (the list the call before drew goes to the screen) and then draws its own. So what a
 * call draws is shown, hidden or checked by the next call's swap: pend is the kind of the list waiting. */
enum { PIC_REAL, PIC_REAL_HIDDEN, PIC_BLENDED };
static int pend = PIC_REAL;
static unsigned tris_prev, tris_cur;     /* the real pictures of ticks N-1 and N */
static int frame_check(void);
static void race_render(X86 *c, int kind) {
    int was = pend;
    glide_hide = was == PIC_REAL_HIDDEN;
    glide_frame_check = was == PIC_BLENDED ? frame_check : NULL;
    ORIG(A_RACE_PICTURE)(c);
    glide_hide = 0;
    glide_frame_check = NULL;
    if (was != PIC_BLENDED) { tris_prev = tris_cur; tris_cur = glide_stats.tris; }   /* counted at the swap: that list's */
    pend = kind;
}

enum {
    G_STEP = D_STEPS_RUN,                /* the steps the race loop has run (two per tick) */
    G_TICK = D_STEP_TICK,                /* the 32 Hz tick the steps follow: steps run up to twice its value */
    G_CARS = D_CARS,                     /* the cars: pointers (0xad4 bytes each), up to a null */
    R0_LO = D_DATA_LO, R0_HI = D_DATA_HI,  /* DGROUP + .bss */
    R1_LO = 0x20000000,                  /* the runtime's heap */
    PAGE = 4096,
    STEP_NS = 31250000,                  /* one 32 Hz tick: two steps */
    FULL_SCAN = 32,                      /* ticks between scans for the pages that change */
    CAR_LEN = 0xad4, CAR_POS = 8, MAX_CARS = 16,
    NEAR_R = 16,                         /* a car's positions (body, wheels, lights): this close to the car (game units) */
    MAX_GROUPS = MAX_CARS, MAX_ITEMS = 48,
    CUT_REL = 2,                         /* a cut: the camera's offset from the player's car changed by more (game units) */
    G_VIEW = D_VIEW, V_POS = 8, V_ROT = 0x14, V_TRANS = 0x38, V_ROTT = 0x44, MAX_VIEWS = 4,   /* V_TRANS: -(R . pos) */
    HOLD_TICKS = 32,                     /* hysteresis: about a second */
};

static volatile int want_mode;           /* 0 Original, 1 60 fps, 2 120 fps */
static int fixed_q16 = -1, trace, check, force;

/* ---- groups: a car or a camera record, copied at the last two ticks */
typedef struct { uint16_t off; uint8_t kind; } Item;   /* kind 0: a position (3 floats), 1: a rotation (3 x 3 floats) */
typedef struct {
    uint32_t base, len, ref;             /* ref: the offset of the group's own position */
    int have, ok;                        /* have: prev is the tick before (same record) */
    Item it[MAX_ITEMS];
    int nit;
    uint8_t prev[CAR_LEN], cur[CAR_LEN];
    uint8_t saved[CAR_LEN];              /* the record before a picture, put back whole after it (the drawing writes flags
                                          * in it, and its page may not be among the changing pages) */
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
/* cos of the angle between two rotations: (trace(A^T B) - 1) / 2 */
static float rot_cos(const uint8_t *a, const uint8_t *b) {
    float tr = 0;
    for (int i = 0; i < 9; i++) tr += fget(a, 4u * i) * fget(b, 4u * i);
    return (tr - 1) / 2;
}

static void set_group(int i, uint32_t base, uint32_t len, uint32_t ref) {
    Group *g = &grp[i];
    if (g->base != base || g->len != len) { g->have = 0; g->base = base; g->len = len; }
    g->ref = ref;
}

/* at each new tick: the groups' records, the copies, and what to blend */
static unsigned n_cut, n_car_skip;
static void groups_take(int consecutive) {
    int n = 0;
    for (int k = 0; k < MAX_CARS; k++) {
        uint32_t p = rd32(G_CARS + 4u * (uint32_t)k);
        if (!p || !in_mem(p, CAR_LEN)) break;
        float x = fget(M + p, CAR_POS), y = fget(M + p, CAR_POS + 4), z = fget(M + p, CAR_POS + 8);
        if (!finite_f(x) || !finite_f(y) || !finite_f(z) || (x == 0 && y == 0 && z == 0)) break;
        set_group(n++, p, CAR_LEN, CAR_POS);
    }
    for (int i = n; i < ngrp; i++) grp[i].have = 0, grp[i].base = 0;
    ngrp = n;
    for (int i = 0; i < ngrp; i++) {
        Group *g = &grp[i];
        int had = g->have && consecutive;
        memcpy(g->prev, g->cur, g->len);
        memcpy(g->cur, M + g->base, g->len);
        g->have = 1;
        g->nit = 0;
        g->ok = 0;
        if (!had) continue;
        /* rotations first, then positions near the group's own position at both ticks */
        uint8_t used[CAR_LEN / 4] = { 0 };
        int jump = 0;
        for (uint32_t o = 0; o + 36 <= g->len && g->nit < MAX_ITEMS; o += 4) {
            if (!rotation(g->prev + o) || !rotation(g->cur + o)) continue;
            for (int w = 0; w < 9; w++) used[o / 4 + w] = 1;
            if (memcmp(g->prev + o, g->cur + o, 36)) {
                if (rot_cos(g->prev + o, g->cur + o) < 0.5f) jump = 1;
                g->it[g->nit++] = (Item){ (uint16_t)o, 1 };
            }
            o += 32;
        }
        float pr[3], cr[3];
        for (int a = 0; a < 3; a++) pr[a] = fget(g->prev, g->ref + 4u * a), cr[a] = fget(g->cur, g->ref + 4u * a);
        float d2 = 0;
        for (int a = 0; a < 3; a++) d2 += (cr[a] - pr[a]) * (cr[a] - pr[a]);
        if (d2 > 30.0f * 30.0f) jump = 1;
        /* the group's own position first; then other windows of 3, never one that starts on an unchanged word while the
         * word after it changed (it is a window shifted by one: a car once had its z left out that way) */
        if (!used[g->ref / 4] && !used[g->ref / 4 + 1] && !used[g->ref / 4 + 2] && memcmp(g->prev + g->ref, g->cur + g->ref, 12)) {
            for (int w = 0; w < 3; w++) used[g->ref / 4 + w] = 1;
            g->it[g->nit++] = (Item){ (uint16_t)g->ref, 0 };
        }
        for (uint32_t o = 0; o + 12 <= g->len && g->nit < MAX_ITEMS; o += 4) {
            if (used[o / 4] || used[o / 4 + 1] || used[o / 4 + 2] || !memcmp(g->prev + o, g->cur + o, 12)) continue;
            if (!memcmp(g->prev + o, g->cur + o, 4) && o + 16 <= g->len && memcmp(g->prev + o + 12, g->cur + o + 12, 4)) continue;
            /* a position of the car's: within NEAR_R of the car at both ticks, and not a unit vector (a normal or a
             * direction near the world's origin: blended linearly it gets shorter, and the car's lighting darker) */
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

/* ---- blending: positions linear, rotations by quaternion slerp (stays a rotation; the transposed copies agree) */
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

static unsigned n_live;                  /* items left alone: the word changed since the tick (another thread) */
static void write_groups(int q16) {
    float t = (float)q16 / 65536.0f;
    for (int i = 0; i < ngrp; i++) {
        Group *g = &grp[i];
        memcpy(g->saved, M + g->base, g->len);
        if (!g->ok) continue;
        for (int k = 0; k < g->nit; k++) {
            const Item *e = &g->it[k];
            int n = e->kind ? 9 : 3;
            uint32_t a = g->base + e->off;
            if (memcmp(M + a, g->cur + e->off, 4u * n)) { n_live++; continue; }   /* changed since the tick: left alone */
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
    for (int i = 0; i < ngrp; i++) memcpy(M + grp[i].base, grp[i].saved, grp[i].len);
}

/* ---- the camera: the view each race view's 3D part draws with (D_VIEW: position, matrix, -(matrix . position), the
 * transposed matrix). The picture computes it before the 3D part from the steps' camera and the car; at the start of the
 * 3D part 0x4cb4c0 derives the world's matrices and planes from it, and the cars are drawn with the view itself. It is
 * recorded there in the tick's own picture, per view in drawing order (the main view, the mirror, a second player's);
 * in an in-between picture each view gets there the blend of its camera at the last two ticks, whole. */
typedef struct { uint8_t pos[12], rot[36]; float rel[3]; } ViewCam;   /* rel: the camera from the player's car */
static ViewCam view_prev[MAX_VIEWS], view_cur[MAX_VIEWS];
static int nview_prev, nview_cur, view_k, view_mode;   /* view_mode 1: record, 2: blend */
static float view_t;
static int cut;                          /* the main view's camera jumped this tick */
static void view_camera(uint32_t view);
extern void ORIG(A_VIEW_CAMERA)(X86 *c);
void HOOK(A_VIEW_CAMERA)(X86 *c) {       /* eax: the view, set for this picture; the call derives the world's matrices */
    view_camera(c->r[EAX]);
    ORIG(A_VIEW_CAMERA)(c);
}
static void view_camera(uint32_t view) {
    if (!view_mode || view != G_VIEW) return;
    int k = view_k++;
    if (k >= MAX_VIEWS) return;
    if (view_mode == 1) {
        memcpy(view_cur[k].pos, M + G_VIEW + V_POS, 12);
        memcpy(view_cur[k].rot, M + G_VIEW + V_ROT, 36);
        uint32_t car = rd32(G_CARS);
        for (int w = 0; w < 3; w++)
            view_cur[k].rel[w] = fget(view_cur[k].pos, 4u * w) - (car && in_mem(car, CAR_LEN) ? fget(M + car, CAR_POS + 4u * w) : 0);
        nview_cur = k + 1;
        return;
    }
    if (k >= nview_prev || k >= nview_cur) return;
    const ViewCam *a = &view_prev[k], *b = &view_cur[k];
    if (!rotation(a->rot) || !rotation(b->rot)) return;
    float p[3], r[9], rt[9], tr[3];
    for (int w = 0; w < 3; w++) { float x = fget(a->pos, 4u * w), y = fget(b->pos, 4u * w); p[w] = x + (y - x) * view_t; }
    slerp_rot(a->rot, b->rot, view_t, r);
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) rt[3 * j + i] = r[3 * i + j];
        tr[i] = -(r[3 * i] * p[0] + r[3 * i + 1] * p[1] + r[3 * i + 2] * p[2]);
    }
    memcpy(M + G_VIEW + V_POS, p, 12);
    memcpy(M + G_VIEW + V_ROT, r, 36);
    memcpy(M + G_VIEW + V_TRANS, tr, 12);
    memcpy(M + G_VIEW + V_ROTT, rt, 36);
}
static float rel_max;                    /* the largest change of the camera's offset from the car without a cut (trace) */
static int view_jumped(void) {
    if (!nview_prev || !nview_cur) return 1;
    float d2 = 0, r2 = 0;
    for (int w = 0; w < 3; w++) {
        float d = fget(view_cur[0].pos, 4u * w) - fget(view_prev[0].pos, 4u * w), r = view_cur[0].rel[w] - view_prev[0].rel[w];
        d2 += d * d; r2 += r * r;
    }
    if (d2 > 30.0f * 30.0f || r2 > CUT_REL * CUT_REL || !rotation(view_prev[0].rot) || !rotation(view_cur[0].rot) ||
        rot_cos(view_prev[0].rot, view_cur[0].rot) < 0.5f) return 1;
    if (r2 > rel_max * rel_max) rel_max = sqrtf(r2);
    return 0;
}

/* ---- the pages that change (from a scan every FULL_SCAN ticks): written back after each picture */
static size_t n0, npages, cap_pages;
static uint64_t *hash;
static uint32_t *hot;
static size_t nhot;
static uint8_t *scrub;
static size_t scrub_cap;
static unsigned scrubbed;
static uint32_t page_addr(size_t p) { return p < n0 ? R0_LO + (uint32_t)p * PAGE : R1_LO + (uint32_t)(p - n0) * PAGE; }
static int setup(void) {
    if (hash) return 1;
    n0 = (R0_HI - R0_LO) / PAGE;
    cap_pages = n0 + (x86_mem_top() - R1_LO + PAGE - 1) / PAGE + 4096;   /* 16 MB of room to grow */
    hash = calloc(cap_pages, sizeof *hash);
    hot = malloc(cap_pages * sizeof *hot);
    if (!hash || !hot) { free(hash); free(hot); hash = NULL; hot = NULL; return 0; }
    return 1;
}
static uint64_t page_hash(const uint8_t *p) {
    const uint64_t *q = (const uint64_t *)p;
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < PAGE / 8; i++) h = (h ^ q[i]) * 1099511628211ull;
    return h;
}
static int scan(void) {
    npages = n0 + (x86_mem_top() - R1_LO + PAGE - 1) / PAGE;
    if (npages > cap_pages) return 0;
    nhot = 0;
    for (size_t p = 0; p < npages; p++) {
        uint64_t h = page_hash(M + page_addr(p));
        if (h != hash[p] && !x86_in_stack(page_addr(p))) hot[nhot++] = (uint32_t)p;
        hash[p] = h;
    }
    return 1;
}
static void scrub_save(void) {
    if (scrub_cap < nhot) { free(scrub); scrub = malloc(nhot * PAGE); scrub_cap = scrub ? nhot : 0; }
    if (!scrub) return;
    for (size_t i = 0; i < nhot; i++) memcpy(scrub + i * PAGE, M + page_addr(hot[i]), PAGE);
}
static void scrub_restore(void) {
    if (!scrub) return;
    for (size_t i = 0; i < nhot; i++) {
        uint8_t *now = M + page_addr(hot[i]);
        const uint8_t *was = scrub + i * PAGE;
        if (!memcmp(now, was, PAGE)) continue;
        for (int w = 0; w < PAGE; w += 4)
            if (memcmp(now + w, was + w, 4)) { memcpy(now + w, was + w, 4); scrubbed++; }
    }
}

/* ---- the confidence check: the in-between picture's triangles against the real pictures of the two ticks */
static int pic_failed;
static unsigned n_failed, n_pics;
static int frame_check(void) {
    unsigned t = glide_stats.tris, lo = tris_prev < tris_cur ? tris_prev : tris_cur, hi = tris_prev ^ tris_cur ^ lo;
    if (t + t / 8 + 40 >= lo && t <= hi + hi / 8 + 40) return 1;
    pic_failed = 1;
    if (trace && n_failed < 20)
        x86_log("[fps60] picture dropped: %u triangles, the ticks' pictures %u and %u\n", t, tris_prev, tris_cur);
    n_failed++;
    return 0;
}

static uint32_t entry_regs[8];           /* the frame function's arguments (Watcom passes them in registers) */
static uint32_t post_regs[8];            /* the registers after the game's own picture of this tick */
static uint64_t pic_ns = 4000000;        /* an in-between picture's cost (average) */
static void blended_picture(X86 *c, int q16) {
    uint64_t t0 = host_ticks_ns();
    x86_hold_callbacks_begin();          /* the sound mixer must not see blended values */
    x86_hold_threads = 1;                /* nor the game's other threads */
    scrub_save();
    write_groups(q16);
    uint32_t regs[8];
    memcpy(regs, c->r, sizeof regs);
    memcpy(c->r, entry_regs, sizeof regs);   /* as at the game's call (its return address is still on the stack) */
    view_mode = 2; view_k = 0; view_t = (float)q16 / 65536.0f;
    race_render(c, PIC_BLENDED);
    view_mode = 0;
    memcpy(c->r, regs, sizeof regs);
    scrub_restore();
    undo_groups();
    n_pics++;
    if (check) {
        static unsigned bad;
        for (int i = 0; i < ngrp; i++) {
            const Group *g = &grp[i];
            if (memcmp(M + g->base, g->cur, g->len) && bad++ < 20) {
                uint32_t o = 0;
                while (o < g->len && !memcmp(M + g->base + o, g->cur + o, 4)) o += 4;
                x86_log("[fps60] check: car %08x differs from its tick after the picture at +%x: %08x, the tick's %08x\n", g->base, o,
                        rd32(g->base + o), *(const uint32_t *)(g->cur + o));
            }
        }
        if (n_pics % 2000 == 0) x86_log("[fps60] check: %u pictures, %u groups not put back, %u words written back\n", n_pics, bad, scrubbed);
    }
    x86_hold_threads = 0;
    x86_hold_callbacks = 0;
    pic_ns = (pic_ns * 7 + (host_ticks_ns() - t0)) / 8;
}

/* ---- the race loop's picture call */
static int valid, blending, done;        /* done: this tick's pictures are drawn */
static uint32_t last_step;
static const uint64_t tick_ns = STEP_NS;   /* the game's tick: its own 32 Hz clock */
static uint64_t step_t, span_ns = STEP_NS, hid_ns;
static uint32_t seen_tick;
static uint64_t seen_tick_ns;
static int hold;                         /* ticks left at Original (hysteresis) */
static unsigned n_ticks, n_blend_ticks, n_hold_ticks, n_late, n_items, n_split;
static void watch_tick(void) {
    uint32_t t = rd32(G_TICK);
    if (t != seen_tick) { seen_tick = t; seen_tick_ns = host_ticks_ns(); }
}

static void stats(void) {
    if (!trace || ++n_ticks < 300) return;
    x86_log("[nfs4] 60 fps: %u of 300 ticks blended (%u held at Original), %.2f pictures a tick, %u items, %u cuts, "
            "%u cars not blended (jumped), %u pictures dropped, %u late, %u split ticks, camera offset change up to %.2f, picture %.2f ms, the game's %.2f ms, tick %.2f ms, %u live\n",
            n_blend_ticks, n_hold_ticks, n_pics / 300.0, n_items / (n_blend_ticks ? n_blend_ticks : 1), n_cut, n_car_skip,
            n_failed, n_late, n_split, rel_max, pic_ns / 1e6, hid_ns / 1e6, tick_ns / 1e6, n_live);
    rel_max = 0;
    n_ticks = n_blend_ticks = n_hold_ticks = n_pics = n_items = n_cut = n_car_skip = n_failed = n_late = n_live = n_split = 0;
}

/* the k + 1 pictures of this tick, each at its time; one whose time has passed is skipped */
static void pictures(X86 *c, int k, uint32_t s) {
    for (int j = 0; j <= k; j++) {
        uint64_t due = step_t + span_ns * (uint64_t)j / (uint64_t)(k + 1);
        uint64_t next = step_t + span_ns * (uint64_t)(j + 1) / (uint64_t)(k + 1);
        for (;;) {
            uint64_t now = host_ticks_ns();
            if (now >= due || 2 * rd32(G_TICK) > s) break;
            win32_unlocked_sleep_ns(due - now < 1000000 ? due - now : 1000000);
        }
        if (2 * rd32(G_TICK) > s) break;          /* the next tick is due: the steps go first */
        if (j < k && host_ticks_ns() >= next) { n_late++; continue; }
        int q16 = fixed_q16 >= 0 ? fixed_q16 : (int)(65536 * j / (k + 1));
        blended_picture(c, q16);
        memcpy(c->r, post_regs, sizeof post_regs);
        if (pic_failed) { hold = HOLD_TICKS; break; }
    }
    watch_tick();
}

static int fps60_frame(X86 *c) {
    int mode = want_mode;
    if (!mode) { valid = 0; return 0; }
    if (!setup()) { want_mode = 0; return 0; }
    int k = mode == 2 ? 3 : 1;
    uint64_t t0 = host_ticks_ns();
    watch_tick();
    uint32_t s = rd32(G_STEP);
    if (valid && s == last_step) {                    /* the same steps again */
        if (!blending) return 0;                      /* Original: the game draws the same state again */
        /* the race stands (the pause, its menu): the steps stopped for more than three ticks; the game draws its own
         * pictures (the pause menu is drawn by them) until the steps move again, then blending starts afresh */
        if (host_ticks_ns() - step_t > 3 * tick_ns) {
            valid = 0;
            blending = 0;
            if (trace) x86_log("[nfs4] 60 fps: step %u stands; the game draws its own pictures\n", s);
            return 0;
        }
        if (done) {                                   /* this tick's pictures are shown: wait for the next tick */
            uint64_t now = host_ticks_ns(), end = step_t + span_ns;
            if (end > now) win32_unlocked_sleep_ns(end - now < 1000000 ? end - now : 1000000);
            watch_tick();
        }
        c->r[ESP] += 4;                               /* as the game's function returns */
        return 1;
    }
    /* a picture call before the steps caught up with the tick (the loop split a tick after a late picture: an odd step
     * count): nothing is drawn, the loop runs the remaining steps at once. A segment always starts at a tick boundary;
     * a state in the middle of a tick has the car's copies that follow one step behind (wheels, body) one step fresher
     * than at a boundary, and pictures of both kinds in a row jitter. */
    if (valid && 2 * rd32(G_TICK) > s) {
        n_split++;
        c->r[ESP] += 4;
        return 1;
    }
    int consecutive = valid && s > last_step && s - last_step <= 8;
    static uint32_t ticks;
    if (!consecutive || ++ticks % FULL_SCAN == 0) {
        if (!scan()) { x86_log("[nfs4] 60 fps: the heap outgrew the scan; off\n"); want_mode = 0; valid = 0; return 0; }
    }
    uint64_t due = seen_tick == s / 2 ? seen_tick_ns : t0;
    span_ns = tick_ns * (consecutive ? s - last_step : 2) / 2;
    step_t = due;
    last_step = s;
    valid = 1;
    done = 0;
    /* hysteresis: Original for a second after a tick whose pictures would not fit (the game's picture and k + 1
     * in-between pictures in 90 % of a tick) or after a dropped picture */
    if (hold > 0) hold--;
    if (!force && hid_ns + (uint64_t)(k + 1) * pic_ns >= tick_ns * 9 / 10) hold = HOLD_TICKS;
    blending = consecutive && hold == 0 && t0 - step_t < tick_ns / 2;
    memcpy(entry_regs, c->r, sizeof entry_regs);
    uint64_t r0 = host_ticks_ns();
    memcpy(view_prev, view_cur, sizeof view_prev);
    nview_prev = consecutive ? nview_cur : 0;
    nview_cur = 0; view_k = 0; view_mode = 1;
    race_render(c, blending ? PIC_REAL_HIDDEN : PIC_REAL);
    view_mode = 0;
    hid_ns = (hid_ns * 7 + (host_ticks_ns() - r0)) / 8;
    /* the cars as this tick's picture left them (the drawing writes some of their words) */
    groups_take(consecutive);
    cut = view_jumped();
    n_cut += cut && consecutive;
    if (blending && cut) {                            /* a cut: this tick's own picture is shown (at the next swap) */
        blending = 0;
        pend = PIC_REAL;
    }
    if (pic_failed) hold = HOLD_TICKS, pic_failed = 0;   /* found at this picture's swap: the last in-between picture */
    if (!blending) {
        n_hold_ticks += hold > 0; stats(); return 1;
    }
    n_blend_ticks++;
    for (int i = 0; i < ngrp; i++) if (grp[i].ok) n_items += (unsigned)grp[i].nit;
    memcpy(post_regs, c->r, sizeof post_regs);
    pic_failed = 0;
    pictures(c, k, s);
    done = 1;
    stats();
    return 1;
}

void HOOK(A_RACE_PICTURE)(X86 *c) {      /* one race picture (eax: the view setting) */
    if (nfs4_in_race && fps60_frame(c)) return;
    race_render(c, PIC_REAL);
}

/* ---- settings: a row on the overlay's Graphics page (settings.ini), NFSPC_FPS60 overrides at start */
static const char *const fps_choices[] = { "Original (32 fps motion)", "60 fps (experimental)", "120 fps (experimental)" };
static const char *const fps_values[] = { "32", "60", "120" };
static void apply_fps(int choice, int at_start) {
    if (at_start && getenv("NFSPC_FPS60")) return;
    want_mode = choice < 0 ? 0 : choice > 2 ? 2 : choice;
}

void nfs4_fps60_setup(void) {
    const char *e = getenv("NFSPC_FPS60");
    if (e) want_mode = atoi(e) < 0 ? 0 : atoi(e) > 2 ? 2 : atoi(e);
    if ((e = getenv("NFSPC_FPS60_ALPHA"))) fixed_q16 = (int)(atof(e) * 65536.0);
    check = getenv("NFSPC_FPS60_CHECK") != NULL;
    force = getenv("NFSPC_FPS60_FORCE") != NULL;
    trace = getenv("NFSPC_FPS60_TRACE") ? atoi(getenv("NFSPC_FPS60_TRACE")) : 0;
    static const OverlayOption row = {
        .page = "Graphics", .label = "Race frame rate",
        .help = "60 and 120 fps are experimental: pacing can be uneven, Original is the tested mode. Races keep the game's steps (the cars and camera move 32 times a second); 60 or 120 fps draws 2 or 4 "
                "pictures a tick with the cars and the camera moved between the last two ticks (31 ms of extra delay). "
                "A picture that fails its check is not shown, and a machine too slow for the rate gets Original.",
        .where = "Races; menus and movies stay as they are.",
        .choices = fps_choices, .n = 3, .def = 0, .key = "race_fps", .values = fps_values, .apply = apply_fps
    };
    host_add_option(&row);
}
