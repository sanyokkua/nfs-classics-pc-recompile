/* SPDX-License-Identifier: MIT
 * NFS2 SE: test hooks for a repeatable race (they do nothing unless a test asks for them), and the pause's picture rate.
 *
 * The game samples the controls in its timer (0x45a060, 130 Hz: the input word of tick [0x51080c] + 1 goes into a
 * ring of 32 at 0x510618) and the race loop (0x470070) runs one simulation step per tick of [0x51080c] (32.5 Hz),
 * counting them in [0x53ed1c]. Scripted keys written R<seconds> (host.cpp) are applied when the timer samples the
 * tick they belong to, so a scripted race gets the same input at the same steps in every run, whatever the frame rate.
 *
 * NFSPC_TEST_LOCKSTEP=1: a race whose clock does not depend on the Mac's load. The game's timer stands still in the race; after
 * each picture the game thread itself runs the timer's work for one half-step (two of its 130 Hz calls). So every half-step gets one
 * picture, the race loop is never behind, and it runs as fast as it can draw. It says
 * nothing about pacing.
 *
 * NFSPC_SIMLOG=1 logs the player's car every 100 steps (at the first input check of the step, 0x459e90 with action
 * 0x0b; NFSPC_SIMLOG=2: every step): its position (16.16, +0x08) and the six words at +0x58 (orientation) of the car at [0x508a60], and with 2 a line that
 * tests/sim_compare.py reads (all cars, the player's place, a hash of the player's record); NFSPC_SIMDUMP=<step>,<step>,... writes the game's data (0x4c0000..0x560000) at those steps to
 * simdump_<step>.bin in the current folder
 * (then 16 MB of the heap from 0x20000000). NFSPC_TEST_FREEZE=<step> stops the game thread at that race step: the
 * window keeps the last race picture, for comparing settings rows on the same frame. */
#include "win32/win32.h"
#include "host/host.h"
#include "glide/glide.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK 0x51080cu          /* the 32.5 Hz tick count */
#define STEP 0x53ed1cu          /* the race loop's step count (the tick it has simulated up to) */
#define HALF 0x53ed04u          /* its half-step count (one picture each, 65 a second) */
#define PLAYER_CAR 0x508a60u    /* -> the player's car */

static int simlog = -1, simlog_all;
static const char *dumps;
static int freeze_at = -1;      /* NFSPC_TEST_FREEZE=<step>: the game thread stops there (a still race picture for tests) */
static uint32_t race_t0;        /* the tick at the race loop's start */
int nfs2_in_race;               /* inside the race loop (switches.c) */
static int last_logged = -1;
#define in_race nfs2_in_race

static void init(void) {
    if (simlog >= 0) return;
    simlog = getenv("NFSPC_SIMLOG") != NULL;
    simlog_all = simlog && atoi(getenv("NFSPC_SIMLOG")) == 2;
    dumps = getenv("NFSPC_SIMDUMP");
    if (getenv("NFSPC_TEST_FREEZE")) freeze_at = atoi(getenv("NFSPC_TEST_FREEZE"));
}

/* ---- NFSPC_TEST_LOCKSTEP */
enum { T130 = 0x50fc24, T65 = 0x50fc28, T32 = 0x50fc2c, T130B = 0x50fc30 };     /* the timer callback's counts (0x451d00) */
static int lockstep = -1;
static volatile int stand;      /* the timer's own calls do nothing */

static void lockstep_begin(void) {
    if (lockstep < 0) lockstep = getenv("NFSPC_TEST_LOCKSTEP") && atoi(getenv("NFSPC_TEST_LOCKSTEP"));
    if (!lockstep) return;
    stand = 1;
    win32_unlocked_sleep_ns(200000000);             /* the tick thread (0x451d5a) ends the tick it is in */
    wr32(T130, (rd32(T130) + 1) & ~1u);             /* the same phase in every run */
    wr32(T65, (rd32(T65) + 1) & ~1u);
    wr32(TICK, (rd32(TICK) + 31) & ~31u);
    memset(M + 0x510598, 0, 0x100);                 /* the 32 ticks' action words (0x510598, 0x510618) */
}

extern void f_00459fe0(X86 *c);                     /* what the tick thread does after 0x45a060: the tick's controls for the race */
void f_0045a060(X86 *c);
static void lockstep_advance(X86 *c) {              /* 0x451d00 twice, with the tick thread's work done here */
    uint32_t r[8];
    memcpy(r, c->r, sizeof r);
    for (int k = 0; k < 2; k++) {
        wr32(T130B, rd32(T130B) + 1);
        wr32(T130, rd32(T130) + 1);
        if (rd32(T130) & 1) continue;
        wr32(T65, rd32(T65) + 1);
        if (rd32(T65) & 1) continue;
        wr32(T32, rd32(T32) + 1);
        push32(c, 0x451d69);
        f_0045a060(c);
        push32(c, 0x451d6e);
        f_00459fe0(c);
    }
    memcpy(c->r, r, sizeof r);
}

extern void orig_f_00451d00(X86 *c);
void f_00451d00(X86 *c) {           /* the timer callback (130 Hz) */
    if (stand) { c->r[ESP] += 4; return; }
    orig_f_00451d00(c);
}

/* One race picture. In the pause the race loop draws the same half-step as fast as it can, and the pause's camera turns
 * 2.1 degrees a picture: at most 60 a second then, as on a Voodoo, whatever the screen's rate. */
extern void orig_f_0046dc90(X86 *c);
void f_0046dc90(X86 *c) {
    static uint32_t last_half = ~0u;
    uint32_t half = rd32(HALF);
    int still = in_race && half == last_half;
    last_half = half;
    if (still) glide_pace = 1;
    orig_f_0046dc90(c);
    if (still) glide_pace = 0;
    if (stand) lockstep_advance(c);
}

extern void orig_f_00470070(X86 *c);
void f_00470070(X86 *c) {           /* the race loop */
    init();
    lockstep_begin();
    race_t0 = rd32(TICK);
    in_race = 1;
    glide_pace = 0;             /* races keep their own timing; menus and the pause draw at most 60 a second */
    last_logged = -1;
    orig_f_00470070(c);
    in_race = 0;
    stand = 0;
    glide_pace = 1;
}

/* The script's keys of this tick. The game takes keys from window messages in another thread: with the lockstep clock the race stands until that thread had time for them, or a key counts
 * one tick later on a busy Mac. */
static void race_keys(double race_s) {
    static unsigned char was[256];
    int changed = 0;
    host_test_race_time(race_s);
    if (!stand) return;
    for (int vk = 1; vk < 256; vk++) {
        unsigned char now = host_key_down(vk) != 0;
        changed |= now != was[vk];
        was[vk] = now;
    }
    if (changed) win32_unlocked_sleep_ns(200000000);
}

extern void orig_f_0045a060(X86 *c);
void nfs2_switches_tick(double race_s);   /* switches.c: the game's F-keys from the overlay */
void f_0045a060(X86 *c) {           /* the timer samples the controls for tick [TICK] + 1 */
    double race_s = (double)(rd32(TICK) + 1 - race_t0) * 4.0 / 130.0;
    if (in_race) race_keys(race_s);
    orig_f_0045a060(c);
    nfs2_switches_tick(race_s);
    uint32_t tick = rd32(TICK);         /* it advances the tick (0x45a1ca) */
    if (simlog && in_race && tick % 500 == 0) x86_log("[simtime] tick %u at %.3f s\n", tick - race_t0, host_ticks_ns() / 1e9);
}

static uint32_t hash(uint32_t a, uint32_t n) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ M[a + i]) * 16777619u;
    return h;
}
/* every car the race draws ([0x50fc0c], 0x50f918): position +0x08 and orientation +0x58, as one hash each */
static void log_cars(int step, uint32_t car) {
    char cars[16 * 9 + 1] = "";
    uint32_t n = rd32(0x50fc0c);
    for (uint32_t i = 0; i < n && i < 16; i++) {
        uint32_t a = rd32(0x50f918 + 4 * i);
        snprintf(cars + strlen(cars), sizeof cars - strlen(cars), "%s%08x", i ? "," : "", hash(a + 8, 12) * 31 + hash(a + 0x58, 24));
    }
    x86_log("[fps60] sim step %d cars %s car %08x %08x %08x %08x rec %08x\n", step, cars, rd32(car + 8), rd32(car + 12), rd32(car + 16),
            hash(car + 0x58, 24), hash(car, 0x690));
}

static int listed(const char *list, int step) {
    for (const char *p = list; p && *p;) {
        if (atoi(p) == step) return 1;
        p = strchr(p, ',');
        if (p) p++;
    }
    return 0;
}

extern void orig_f_00459e90(X86 *c);
void f_00459e90(X86 *c) {           /* an input check (action eax, player edx); 0x0b is the first in a step */
    init();
    if (in_race && freeze_at >= 0 && (int)(rd32(STEP) - race_t0) >= freeze_at) {
        x86_log("[simtest] the game thread stops at step %d (NFSPC_TEST_FREEZE)\n", (int)(rd32(STEP) - race_t0));
        for (;;) win32_unlocked_sleep_ns(100000000);
    }
    if (in_race && (simlog || dumps) && (c->r[EAX] & 0xff) == 0x0b) {
        int step = (int)(rd32(STEP) - race_t0);
        if (step != last_logged) {
            last_logged = step;
            uint32_t car = rd32(PLAYER_CAR);
            if (simlog && (step % 100 == 0 || simlog_all) && car) {
                x86_log("[sim] step %d: pos %d %d %d, orient %08x %08x %08x %08x %08x %08x\n", step, (int)rd32(car + 8),
                        (int)rd32(car + 12), (int)rd32(car + 16), rd32(car + 0x58), rd32(car + 0x5c), rd32(car + 0x60),
                        rd32(car + 0x64), rd32(car + 0x68), rd32(car + 0x6c));
                if (simlog_all) log_cars(step, car);
                if (simlog_all || step % 500 == 0) x86_log("[simtime] step %d at %.3f s\n", step, host_ticks_ns() / 1e9);
            }
            if (dumps && listed(dumps, step)) {
                char name[64];
                snprintf(name, sizeof name, "simdump_%d.bin", step);
                FILE *f = fopen(name, "wb");
                if (f) { fwrite(M + 0x4c0000, 1, 0xa0000, f); fwrite(M + 0x20000000, 1, 0x1000000, f); fclose(f); }
            }
        }
    }
    orig_f_00459e90(c);
}
