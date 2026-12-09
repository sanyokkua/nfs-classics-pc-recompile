/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS3: test hooks for a repeatable race (they do nothing unless a test asks for them).
 *
 * A thread (0x42dc20) waits on the timer's event and samples the controls (0x48f550, 32 Hz): the action word of tick
 * [0x79c4ac] + 1 goes into a ring of 32 at 0x79c2b8. The race loop (0x4c4e40) runs two simulation steps per tick
 * (0x4c48d0, counting them in [0x7d3684]). Scripted keys written R<seconds> (host.cpp) are applied when the sampler
 * reads the tick they belong to, so a scripted race gets the same input at the same steps in every run.
 *
 * NFSPC_SIMLOG=1 logs the player's car every 100 steps (2: every step): its position and a hash of the car; NFSPC_SIMDUMP=<step>,<step>,... writes the
 * game's data (0x536000..0xa19000) and 16 MB of the heap at those steps to simdump_<step>.bin in the current folder;
 * NFSPC_TEST_FREEZE=<step> stops the game thread at that step (a still race picture for comparing settings rows). */
#include "../../runtime/win32/win32.h"
#include "../../runtime/host/host.h"
#include "../../runtime/x86/x87.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK 0x79c4acu          /* the input tick (32 Hz): the last sampled */
#define STEP 0x7d3684u          /* the race steps done (64 a second) */
#define PLAYER_CAR 0x5efac8u    /* -> player 1's car (cars are 0x9ac bytes from 0x5e1120; float position at +0x98) */
#define CAR_SIZE 0x9acu
#define D_LO 0x536000u
#ifdef NFS3_MODERN_PATCH
#define D_HI 0xa1f000u     /* VEG's Modern Patch: a larger .bss */
#else
#define D_HI 0xa19000u
#endif

static int simlog = -1, simlog_all;
static const char *dumps;
static int freeze_at = -1;
static uint32_t race_t0, step0;
int nfs3_in_race;

static void init(void) {
    if (simlog >= 0) return;
    simlog = getenv("NFSPC_SIMLOG") != NULL;
    simlog_all = simlog && atoi(getenv("NFSPC_SIMLOG")) == 2;
    dumps = getenv("NFSPC_SIMDUMP");
    if (getenv("NFSPC_TEST_FREEZE")) freeze_at = atoi(getenv("NFSPC_TEST_FREEZE"));
}

extern void orig_f_004c4e40(X86 *c);
void f_004c4e40(X86 *c) {           /* the race loop */
    init();
    race_t0 = rd32(TICK);
    step0 = rd32(STEP);
    nfs3_in_race = 1;
    x86_log("[simtest] race loop starts: tick %u, step %u\n", race_t0, step0);
    orig_f_004c4e40(c);
    nfs3_in_race = 0;
    void nfs3_render_race_end(void);   /* render.c: back to the 4:3 picture for the front end */
    nfs3_render_race_end();
}

uint64_t nfs3_tick_ns[64];
uint32_t nfs3_tick_at[64] = { 1 };
extern void orig_f_0048f550(X86 *c);
void f_0048f550(X86 *c) {           /* sample the controls for tick [TICK] + 1 */
    if (nfs3_in_race) host_test_race_time((double)(rd32(TICK) + 1 - race_t0) / 32.0);
    orig_f_0048f550(c);
    uint32_t tick = rd32(TICK);
    if (nfs3_tick_at[tick & 63] != tick) { nfs3_tick_at[tick & 63] = tick; nfs3_tick_ns[tick & 63] = host_ticks_ns(); }
}

static int listed(const char *list, int step) {
    for (const char *p = list; p && *p;) {
        if (atoi(p) == step) return 1;
        p = strchr(p, ',');
        if (p) p++;
    }
    return 0;
}

extern void orig_f_004c48d0(X86 *c);
void f_004c48d0(X86 *c) {           /* one race step */
    init();
    if (nfs3_in_race) {
        int step = (int)(rd32(STEP) - step0);
        if (freeze_at >= 0 && step >= freeze_at) {
            x86_log("[simtest] the game thread stops at step %d (NFSPC_TEST_FREEZE)\n", step);
            for (;;) win32_unlocked_sleep_ns(100000000);
        }
        uint32_t car = rd32(PLAYER_CAR);
        if (simlog && (step % 100 == 0 || simlog_all) && car) {
            uint32_t h = 2166136261u;   /* FNV-1a of the car but a random shake: 0x4295a0 sets +0x8c4..+0x8d3 with the
                                         * C library's rand(), whose state other code also advances, and 0x42a7d0 adds
                                         * it into +0x920/+0x924 (two runs at the same setting differ there, nothing
                                         * else in the car does). Nor +0x8b4..+0x8bb: the race view's drawing keeps
                                         * a value of its own there for each car (written by 0x4bbba0, called from the
                                         * view's 3D part 0x4bc160, and read only by its callees 0x4b7f80..0x4bbad0),
                                         * so it follows the pictures drawn, not the simulation (60 / 120 fps).
                                         * Nor +0x93c..+0x943: written by 0x4b90e0 and read only by its callers, all
                                         * in that drawing code; VEG's Modern Patch makes 0x4b90e0 read the car's
                                         * +0x8c0 instead of a global, so there it changes with each picture */
            for (uint32_t i = 0; i < CAR_SIZE; i++)
                if ((i < 0x8b4 || i >= 0x8bc) && (i < 0x8c4 || i >= 0x8d4) && (i < 0x920 || i >= 0x928) &&
                    (i < 0x93c || i >= 0x944))
                    h = (h ^ M[car + i]) * 16777619u;
            float x = rdf32(car + 0x98), y = rdf32(car + 0x9c), z = rdf32(car + 0xa0);
            x86_log("[sim] step %d tick %d: pos %.4f %.4f %.4f (%08x %08x %08x), car %08x\n", step,
                    (int)(rd32(TICK) - race_t0), x, y, z, rd32(car + 0x98), rd32(car + 0x9c), rd32(car + 0xa0), h);
        }
        if (dumps && listed(dumps, step)) {
            char name[64];
            snprintf(name, sizeof name, "simdump_%d.bin", step);
            FILE *f = fopen(name, "wb");
            if (f) { fwrite(M + D_LO, 1, D_HI - D_LO, f); fwrite(M + 0x20000000, 1, 0x1000000, f); fclose(f); }
        }
    }
    orig_f_004c48d0(c);
    void nfs3_fps60_step(void);     /* fps60.c: the camera and the cars at the end of the step */
    if (nfs3_in_race) nfs3_fps60_step();
}

/* NFSPC_SIMLOG=3: the step each race picture shows, and when (to see how steps fall between pictures) */
extern void orig_f_004bc680(X86 *c);
int nfs3_fps60_frame(X86 *c);       /* fps60.c: 60 / 120 fps pictures */
void f_004bc680(X86 *c) {           /* one race picture */
    init();
    if (nfs3_fps60_frame(c)) return;
    if (nfs3_in_race && simlog && atoi(getenv("NFSPC_SIMLOG")) == 3)
        x86_log("[pic] step %d at %.2f ms\n", (int)(rd32(STEP) - step0), host_ticks_ns() / 1e6);
    orig_f_004bc680(c);
}
