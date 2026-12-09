/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS2 SE: test hooks for a repeatable race (they do nothing unless a test asks for them).
 *
 * The game samples the controls in its timer (0x45a060, 130 Hz: the input word of tick [0x51080c] + 1 goes into a
 * ring of 32 at 0x510618) and the race loop (0x470070) runs one simulation step per tick of [0x51080c] (32.5 Hz),
 * counting them in [0x53ed1c]. Scripted keys written R<seconds> (host.cpp) are applied when the timer samples the
 * tick they belong to, so a scripted race gets the same input at the same steps in every run, whatever the frame rate.
 *
 * NFSPC_SIMLOG=1 logs the player's car every 100 steps (at the first input check of the step, 0x459e90 with action
 * 0x0b; NFSPC_SIMLOG=2: every step): its position (16.16, +0x08) and the six words at +0x58 (orientation) of the car at [0x508a60]; NFSPC_SIMDUMP=<step>,<step>,... writes the game's data (0x4c0000..0x560000) at those steps to
 * simdump_<step>.bin in the current folder
 * (then 16 MB of the heap from 0x20000000). NFSPC_TEST_FREEZE=<step> stops the game thread at that race step: the
 * window keeps the last race picture, for comparing settings rows on the same frame. */
#include "../../runtime/win32/win32.h"
#include "../../runtime/host/host.h"
#include "../../runtime/glide/glide.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK 0x51080cu          /* the 32.5 Hz tick count */
#define STEP 0x53ed1cu          /* the race loop's step count (the tick it has simulated up to) */
#define PLAYER_CAR 0x508a60u    /* -> the player's car */

static int simlog = -1, simlog_all;
static const char *dumps;
static int freeze_at = -1;      /* NFSPC_TEST_FREEZE=<step>: the game thread stops there (a still race picture for tests) */
static uint32_t race_t0;        /* the tick at the race loop's start */
int nfs2_in_race;               /* inside the race loop (fps60.c) */
static int last_logged = -1;
#define in_race nfs2_in_race

static void init(void) {
    if (simlog >= 0) return;
    simlog = getenv("NFSPC_SIMLOG") != NULL;
    simlog_all = simlog && atoi(getenv("NFSPC_SIMLOG")) == 2;
    dumps = getenv("NFSPC_SIMDUMP");
    if (getenv("NFSPC_TEST_FREEZE")) freeze_at = atoi(getenv("NFSPC_TEST_FREEZE"));
}

extern void orig_f_00470070(X86 *c);
void f_00470070(X86 *c) {           /* the race loop */
    init();
    race_t0 = rd32(TICK);
    in_race = 1;
    glide_pace = 0;             /* races keep their own timing (fps60.c); menus and the pause draw at most 60 a second */
    last_logged = -1;
    orig_f_00470070(c);
    in_race = 0;
    glide_pace = 1;
}

uint64_t nfs2_tick_ns[64];      /* when the tick reached each value (index value & 63) */
uint32_t nfs2_tick_at[64] = { 1 };  /* that value (entry 0 holds 1: none yet) */
extern void orig_f_0045a060(X86 *c);
void nfs2_switches_tick(double race_s);   /* switches.c: the game's F-keys from the overlay */
void f_0045a060(X86 *c) {           /* the timer samples the controls for tick [TICK] + 1 */
    double race_s = (double)(rd32(TICK) + 1 - race_t0) * 4.0 / 130.0;
    if (in_race) host_test_race_time(race_s);
    orig_f_0045a060(c);
    nfs2_switches_tick(race_s);
    uint32_t tick = rd32(TICK);         /* it advances the tick (0x45a1ca): its time is the steps' clock (fps60.c) */
    if (nfs2_tick_at[tick & 63] != tick) { nfs2_tick_at[tick & 63] = tick; nfs2_tick_ns[tick & 63] = host_ticks_ns(); }
    if (simlog && in_race && tick % 500 == 0) x86_log("[simtime] tick %u at %.3f s\n", tick - race_t0, host_ticks_ns() / 1e9);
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
