/* SPDX-License-Identifier: MIT
 * NFS4: test hooks for a repeatable race (they do nothing unless a test asks for them). The same scheme as NFS3:
 * a thread (0x459600) samples the controls (0x4dd090, 32 Hz, tick [0x814608], ring of 32 at 0x8144f0); the race loop
 * (0x518660) runs 64 simulation steps a second (0x517b70, counted in [0x84e11c]). Scripted keys written R<seconds>
 * (host.cpp) are applied when the sampler reads the tick they belong to.
 *
 * NFSPC_TEST_LOCKSTEP=1: a race whose clock does not depend on the Mac's load. The game's 128 Hz timer routine (0x459e10) is out of the
 * timer's list during the race; after each race picture call the game thread does its work for one 32 Hz tick and samples the controls
 * as the input thread (0x459dd0) does. So every tick gets one picture call and the race runs as fast as it can draw. It says nothing about pacing.
 * The race's random seed (0x503ef0, GetTickCount) is always the same: the same opponents, colours and sky.
 *
 * NFSPC_SIMLOG=1 logs the player's car every 100 steps (2: every step): its position, a hash of the car and one of all cars' positions;
 * NFSPC_SIMDUMP=<step>,... writes the player's car (0xad4 bytes) at those steps to simdump_<step>.bin in the current
 * folder; NFSPC_TEST_FREEZE=<step> stops the game thread at that step (a still race picture for comparing settings). */
#include "win32/win32.h"
#include "host/host.h"
#include "addr.h"
#include "x87.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK D_TICK          /* the input tick (32 Hz): the last sampled */
#define STEP D_STEP          /* the race steps done (64 a second) */
#define CARS D_CARS          /* -> the cars (0xad4 bytes each, float position at +8); [0] is player 1 */
#define CAR_SIZE 0xad4u

static int simlog = -1, simlog_all;
static const char *dumps;
static int freeze_at = -1;
static uint32_t race_t0, step0;
static int in_race;            /* inside the race loop */

static void init(void) {
    if (simlog >= 0) return;
    simlog = getenv("NFSPC_SIMLOG") != NULL;
    simlog_all = simlog && atoi(getenv("NFSPC_SIMLOG")) == 2;
    dumps = getenv("NFSPC_SIMDUMP");
    if (getenv("NFSPC_TEST_FREEZE")) freeze_at = atoi(getenv("NFSPC_TEST_FREEZE"));
}

/* ---- NFSPC_TEST_LOCKSTEP */
enum { TIMER_LIST = 0x9e6ce0, TIMER_ROUTINE = 0x459e10,      /* the timer thread's 8 routines (0x5486c0); the race clock's */
       T128 = 0x6813ac, T64 = 0x6813b0, T32 = 0x6813b4, T128B = 0x6813bc };   /* the counts it keeps */
static int lockstep;           /* its timer routine's place in the list + 1 */
static void lockstep_begin(void) {
    const char *e = getenv("NFSPC_TEST_LOCKSTEP");
    if (!e || !atoi(e)) return;
    for (uint32_t i = 0; i < 8; i++)
        if (rd32(TIMER_LIST + 4 * i) == TIMER_ROUTINE) { wr32(TIMER_LIST + 4 * i, 0); lockstep = (int)i + 1; }
    if (!lockstep) { x86_log("[simtest] lockstep: the timer routine is not in the list\n"); return; }
    win32_unlocked_sleep_ns(200000000);          /* the input thread ends the tick it is in */
    wr32(T128, 0x20000); wr32(T128B, 0x20000); wr32(T64, 0x10000); wr32(T32, 0x8000);   /* the same clock in every run */
    wr32(TICK, (rd32(TICK) + 31) & ~31u);
}
static void lockstep_end(void) {
    if (lockstep) wr32(TIMER_LIST + 4 * (uint32_t)(lockstep - 1), TIMER_ROUTINE);
    lockstep = 0;
}
void HOOK(A_SAMPLE_INPUT)(X86 *c);
static void lockstep_advance(X86 *c) {           /* one 32 Hz tick */
    uint32_t r[8];
    memcpy(r, c->r, sizeof r);
    wr32(T128, rd32(T128) + 4);
    wr32(T128B, rd32(T128B) + 4);
    wr32(T64, rd32(T64) + 2);
    wr32(T32, rd32(T32) + 1);
    push32(c, 0x459dec);
    HOOK(A_SAMPLE_INPUT)(c);
    memcpy(c->r, r, sizeof r);
}

extern void ORIG(A_RACE_PICTURE)(X86 *c);
void HOOK(A_RACE_PICTURE)(X86 *c) {          /* one race picture */
    ORIG(A_RACE_PICTURE)(c);
    if (lockstep) lockstep_advance(c);
}

extern void ORIG(A_SEED_TIME)(X86 *c);
void HOOK(A_SEED_TIME)(X86 *c) {             /* GetTickCount as the race's random seed: the opponents, their colours, the sky */
    ORIG(A_SEED_TIME)(c);
    const char *e = getenv("NFSPC_TEST_LOCKSTEP");
    if (e && atoi(e)) c->r[EAX] = 1000000;
}

extern void ORIG(A_RACE_LOOP)(X86 *c);
void HOOK(A_RACE_LOOP)(X86 *c) {           /* the race loop */
    init();
    lockstep_begin();
    race_t0 = rd32(TICK);
    step0 = rd32(STEP);
    in_race = 1;
    x86_log("[simtest] race loop starts: tick %u, step %u\n", race_t0, step0);
    ORIG(A_RACE_LOOP)(c);
    in_race = 0;
    lockstep_end();
}

/* The script's keys of this tick. The game takes keys from window messages in another thread: with the lockstep clock the race stands
 * until that thread had time for them, or a key counts one tick later on a busy Mac. */
static void race_keys(double race_s) {
    static unsigned char was[256];
    int changed = 0;
    host_test_race_time(race_s);
    if (!lockstep) return;
    for (int vk = 1; vk < 256; vk++) {
        unsigned char now = host_key_down(vk) != 0;
        changed |= now != was[vk];
        was[vk] = now;
    }
    if (changed) win32_unlocked_sleep_ns(200000000);
}

extern void ORIG(A_SAMPLE_INPUT)(X86 *c);
void HOOK(A_SAMPLE_INPUT)(X86 *c) {           /* sample the controls for tick [TICK] + 1 */
    if (in_race) race_keys((double)(rd32(TICK) + 1 - race_t0) / 32.0);
    ORIG(A_SAMPLE_INPUT)(c);
}

static int listed(const char *list, int step) {
    for (const char *p = list; p && *p;) {
        if (atoi(p) == step) return 1;
        p = strchr(p, ',');
        if (p) p++;
    }
    return 0;
}

extern void ORIG(A_RACE_STEP)(X86 *c);
void HOOK(A_RACE_STEP)(X86 *c) {           /* one race step */
    init();
    if (in_race) {
        int step = (int)(rd32(STEP) - step0);
        if (freeze_at >= 0 && step >= freeze_at) {
            x86_log("[simtest] the game thread stops at step %d (NFSPC_TEST_FREEZE)\n", step);
            for (;;) win32_unlocked_sleep_ns(100000000);
        }
        uint32_t car = rd32(CARS);
        if (simlog && (step % 100 == 0 || simlog_all) && car) {
            uint32_t h = 2166136261u;   /* FNV-1a of the car's first 0x900 bytes. Two runs at the same setting
                                         * differ only after that, in +0x908..+0x9bb (seen in car dumps every 100
                                         * steps): a random shake (+0x91c..+0x92b with the sign flipped between runs,
                                         * +0x974/+0x978, +0x988), a float at +0x908 and a handle at +0x9b4/+0x9b8 */
            for (uint32_t i = 0; i < 0x900; i++) h = (h ^ M[car + i]) * 16777619u;
            uint32_t all = 2166136261u;
            for (uint32_t k = 0, a; k < 16 && (a = rd32(CARS + 4 * k)) != 0; k++)
                for (uint32_t i = 8; i < 20; i++) all = (all ^ M[a + i]) * 16777619u;
            x86_log("[sim] step %d tick %d: pos %.4f %.4f %.4f (%08x %08x %08x), car %08x all %08x\n", step,
                    (int)(rd32(TICK) - race_t0), rdf32(car + 8), rdf32(car + 12), rdf32(car + 16), rd32(car + 8),
                    rd32(car + 12), rd32(car + 16), h, all);
        }
        if (dumps && car && listed(dumps, step)) {
            char name[64];
            snprintf(name, sizeof name, "simdump_%d.bin", step);
            FILE *f = fopen(name, "wb");
            if (f) { fwrite(M + car, 1, CAR_SIZE, f); fclose(f); }
            /* NFSPC_SIMDUMP_RANGE=lo-hi (hex): that memory too, to simrange_<step>.bin */
            unsigned lo, hi;
            if (getenv("NFSPC_SIMDUMP_RANGE") && sscanf(getenv("NFSPC_SIMDUMP_RANGE"), "%x-%x", &lo, &hi) == 2 && hi > lo) {
                snprintf(name, sizeof name, "simrange_%d.bin", step);
                if ((f = fopen(name, "wb"))) { fwrite(M + lo, 1, hi - lo, f); fclose(f); }
            }
        }
    }
    ORIG(A_RACE_STEP)(c);
}
