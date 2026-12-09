/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS4: test hooks for a repeatable race (they do nothing unless a test asks for them). The same scheme as NFS3:
 * a thread (0x459600) samples the controls (0x4dd090, 32 Hz, tick [0x814608], ring of 32 at 0x8144f0); the race loop
 * (0x518660) runs 64 simulation steps a second (0x517b70, counted in [0x84e11c]). Scripted keys written R<seconds>
 * (host.cpp) are applied when the sampler reads the tick they belong to.
 *
 * NFSPC_SIMLOG=1 logs the player's car every 100 steps (2: every step): its position and a hash of the car;
 * NFSPC_SIMDUMP=<step>,... writes the player's car (0xad4 bytes) at those steps to simdump_<step>.bin in the current
 * folder; NFSPC_TEST_FREEZE=<step> stops the game thread at that step (a still race picture for comparing settings). */
#include "../../runtime/win32/win32.h"
#include "../../runtime/host/host.h"
#include "addr.h"
#include "../../runtime/x86/x87.h"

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
int nfs4_in_race;              /* inside the race loop (fps60.c) */

static void init(void) {
    if (simlog >= 0) return;
    simlog = getenv("NFSPC_SIMLOG") != NULL;
    simlog_all = simlog && atoi(getenv("NFSPC_SIMLOG")) == 2;
    dumps = getenv("NFSPC_SIMDUMP");
    if (getenv("NFSPC_TEST_FREEZE")) freeze_at = atoi(getenv("NFSPC_TEST_FREEZE"));
}

extern void ORIG(A_RACE_LOOP)(X86 *c);
void HOOK(A_RACE_LOOP)(X86 *c) {           /* the race loop */
    init();
    race_t0 = rd32(TICK);
    step0 = rd32(STEP);
    nfs4_in_race = 1;
    x86_log("[simtest] race loop starts: tick %u, step %u\n", race_t0, step0);
    ORIG(A_RACE_LOOP)(c);
    nfs4_in_race = 0;
}

extern void ORIG(A_SAMPLE_INPUT)(X86 *c);
void HOOK(A_SAMPLE_INPUT)(X86 *c) {           /* sample the controls for tick [TICK] + 1 */
    if (nfs4_in_race) host_test_race_time((double)(rd32(TICK) + 1 - race_t0) / 32.0);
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
    if (nfs4_in_race) {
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
            x86_log("[sim] step %d tick %d: pos %.4f %.4f %.4f (%08x %08x %08x), car %08x\n", step,
                    (int)(rd32(TICK) - race_t0), rdf32(car + 8), rdf32(car + 12), rdf32(car + 16), rd32(car + 8),
                    rd32(car + 12), rd32(car + 16), h);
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
