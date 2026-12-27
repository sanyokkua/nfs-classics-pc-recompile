/* SPDX-License-Identifier: MIT
 * NFS Porsche Unleashed: test hooks for a repeatable race (they do nothing unless a test asks for them).
 *
 * How a race runs (0x4152e0): the world tick 0x4a45d0 runs on the game's timer thread (0x565270, woken by a 128 Hz
 * multimedia timer). Every tick advances the game's clocks (D_CLOCK: [+0] each tick, [+4] every 2nd, [+8] every 4th);
 * every 4th tick samples the controls (0x413800: into the ring at 0x5e99dc, D_SAMPLES + 1). Each race frame (the loop
 * at 0x41540e) runs the steps 0x414ff0 up to twice the samples taken (D_TARGET; D_STEP counts the steps from a race's
 * load) and then draws one picture. So how many steps a frame runs, and after which step a picture is drawn, follow the
 * host's timing; the steps themselves only see the samples.
 *
 * Test aids:
 * - NFSPC_TEST_LOCKSTEP=<n>: in a race the timer thread runs n ticks for each race frame, at the frame's top, while the
 *   frame waits for them; at the race's start the clocks first run on to the same phase (the tick before a sample).
 *   The race then no longer depends on the host's timing: two runs draw the same pictures after the same steps.
 * - NFSPC_TEST_SEED=<n>: a race's set-up draws its random numbers (the opponents' liveries, rand() % 8 at 0x4eedb1, and
 *   more) from the C library's rand, whose state depends on how many front-end pictures (their particles) were drawn
 *   before; the race load then seeds it with the time (srand at 0x418100). With this, the game thread's rand() from
 *   the race's first car set-up (0x4eeda0) to that srand gives the C library's numbers from seed n instead.
 * - Ticks are counted from the race's start (lockstep) or its first frame; scripted keys written R<seconds> (host.cpp)
 *   are applied at the tick they belong to (64 ticks each: half a second of the race).
 * - NFSPC_SIMLOG=1 logs every 64th tick (2: every tick and every frame): the step and an FNV-1a hash of guest memory,
 *   NFSPC_SIMLOG_RANGE=lo-hi (hex) or by default each car's position and orientation
 *   (the car table D_CARS: +0x330, 3 words; +0x364, 9 words).
 * - NFSPC_TEST_FREEZE=<tick> stops the timer thread at that tick (with lockstep the race then stands at the frame drawn
 *   last: a still race picture for comparing runs and settings). NFSPC_TEST_DUMP=<file>: the data section (0x5cb000,
 *   0xf7000 bytes) at tick 128; with NFSPC_TEST_DUMP_TICKS=<tick>,... the data section and then the heap (0x20000000 on)
 *   at those ticks, to <file>.<tick>. */
#include "win32/win32.h"
#include "host/host.h"

#include "x87.h"
#include "addr.h"

#include <stdio.h>
#include <stdlib.h>

static int simlog = -1, simlog_all, freeze_at = -1, lockstep, seed = -1;
static unsigned range_lo, range_hi;

static void init(void) {
    if (simlog >= 0) return;
    simlog = getenv("NFSPC_SIMLOG") != NULL;
    simlog_all = simlog && atoi(getenv("NFSPC_SIMLOG")) == 2;
    if (getenv("NFSPC_TEST_FREEZE")) freeze_at = atoi(getenv("NFSPC_TEST_FREEZE"));
    if (getenv("NFSPC_TEST_LOCKSTEP")) lockstep = atoi(getenv("NFSPC_TEST_LOCKSTEP"));
    if (getenv("NFSPC_TEST_SEED")) seed = atoi(getenv("NFSPC_TEST_SEED"));
    if (!getenv("NFSPC_SIMLOG_RANGE") || sscanf(getenv("NFSPC_SIMLOG_RANGE"), "%x-%x", &range_lo, &range_hi) != 2)
        range_lo = range_hi = 0;          /* the cars */
}

static volatile int ticks = -1;      /* world ticks (0x4a45d0 calls) since the race started; -1 outside a race */
static volatile int allowed;         /* lockstep: the ticks the frames so far allow */
static volatile int ticks_done;      /* lockstep: the ticks that have run to their end */
static volatile int aligning;        /* lockstep: the race waits for the clocks' phase */
int nfs5_in_race;                      /* inside a race (game thread) */
static X86 *seeded;                  /* NFSPC_TEST_SEED: the game thread, from a race's first car set-up to its srand */
static uint32_t seed_state, seed_n;

static void set_ticks(int t) {
    __atomic_store_n(&allowed, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&ticks_done, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&ticks, t, __ATOMIC_SEQ_CST);
}
static void race_starts(void) {
    x86_log("[simtest] race loop starts: clocks %u %u %u, samples %u, step %u\n", rd32(D_CLOCK), rd32(D_CLOCK + 4),
            rd32(D_CLOCK + 8), rd32(D_SAMPLES), rd32(D_STEP));
}

extern void ORIG(A_RACE)(X86 *c);
void HOOK(A_RACE)(X86 *c) {               /* a race, from its set-up to its end (game thread) */
    init();
    nfs5_in_race = 1;
    if (lockstep) {                       /* the timer thread runs the clocks to the phase and stops (HOOK(A_WORLD_TICK)) */
        __atomic_store_n(&ticks, -1, __ATOMIC_SEQ_CST);
        __atomic_store_n(&aligning, 1, __ATOMIC_SEQ_CST);
        while (__atomic_load_n(&aligning, __ATOMIC_SEQ_CST)) win32_unlocked_sleep_ns(200000);
        race_starts();
    }
    ORIG(A_RACE)(c);
    nfs5_in_race = 0;
    __atomic_store_n(&ticks, -1, __ATOMIC_SEQ_CST);   /* the timer thread runs freely again */
}

/* NFSPC_TEST_WATCH=<car>: the player's camera goes along with that car of the race (an opponent drives the whole track by
 * itself; the player's car stands), so a picture can be taken anywhere on a track. Each second logs where the car is. */
static void watch_car(void) {
    static int car = -2;
    if (car == -2) car = getenv("NFSPC_TEST_WATCH") ? atoi(getenv("NFSPC_TEST_WATCH")) : -1;
    uint32_t at = car >= 0 && car < (int)D_NCARS ? rd32(D_CARS + 4 * (uint32_t)car) : 0;
    if (at < 0x20000000u || at + 0x1244u > x86_mem_top()) return;
    wr32(D_CAMS, at);
    static int said = -1;
    if (ticks / 64 != said) said = ticks / 64, x86_log("[watch] tick %d: car %d at %.1f %.1f %.1f\n", ticks, car, rdf32(at + 0x330), rdf32(at + 0x334), rdf32(at + 0x338));
}

extern void ORIG(A_FRAME_TOP)(X86 *c);
void nfs5_pad_frame(X86 *c);              /* padsetup.c */
void HOOK(A_FRAME_TOP)(X86 *c) {          /* the top of a race frame when called from there (game thread) */
    if (!nfs5_in_race) nfs5_pad_frame(c);
    if (rd32(c->r[ESP]) != R_FRAME_TOP || !nfs5_in_race) { ORIG(A_FRAME_TOP)(c); return; }
    if (ticks < 0 && !lockstep) { set_ticks(0); race_starts(); }
    else if (lockstep) {                  /* the timer thread runs n ticks, now */
        int want = __atomic_add_fetch(&allowed, lockstep, __ATOMIC_SEQ_CST);
        while (__atomic_load_n(&ticks_done, __ATOMIC_SEQ_CST) < want) win32_unlocked_sleep_ns(200000);
    }
    watch_car();
    if (simlog_all)
        x86_log("[sim] frame: tick %d, step %u, samples %u, target %u\n", ticks, rd32(D_STEP), rd32(D_SAMPLES), rd32(D_TARGET));
    ORIG(A_FRAME_TOP)(c);
}

extern void ORIG(A_RACE_STEP)(X86 *c);
void nfs5_render_pin(void);          /* render.c */
void HOOK(A_RACE_STEP)(X86 *c) {          /* one race step */
    nfs5_render_pin();
    ORIG(A_RACE_STEP)(c);
}

extern void ORIG(A_CAR_SETUP)(X86 *c);
void HOOK(A_CAR_SETUP)(X86 *c) {          /* a car's set-up in a race's load (game thread) */
    init();
    if (seed >= 0 && seeded != c) { seeded = c; seed_state = (uint32_t)seed; seed_n = 0; }   /* the race's first car */
    ORIG(A_CAR_SETUP)(c);
}
extern void ORIG(A_RAND)(X86 *c);
void HOOK(A_RAND)(X86 *c) {               /* rand() */
    ORIG(A_RAND)(c);
    if (seeded == c) {
        seed_state = seed_state * 214013u + 2531011u;
        seed_n++;
        c->r[EAX] = seed_state >> 16 & 0x7fff;
    }
}
extern void ORIG(A_SRAND)(X86 *c);
void HOOK(A_SRAND)(X86 *c) {              /* srand() */
    if (seeded == c && rd32(c->r[ESP]) == R_RACE_SRAND) {
        x86_log("[simtest] %u random numbers of the race's set-up from NFSPC_TEST_SEED\n", seed_n);
        seeded = NULL;
    }
    ORIG(A_SRAND)(c);
}

/* The script's keys of this tick. The game takes keys in another thread: with the lockstep clock the race waits until that thread had time for them, or a key counts later on a busy Mac. */
static void test_keys(double race_s) {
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

extern void ORIG(A_WORLD_TICK)(X86 *c);
void HOOK(A_WORLD_TICK)(X86 *c) {          /* one world tick (the timer thread) */
    init();
    if (lockstep && ticks >= 0)               /* lockstep: wait for the frames to allow it */
        while (__atomic_load_n(&ticks, __ATOMIC_SEQ_CST) >= 0 &&
               __atomic_load_n(&ticks, __ATOMIC_SEQ_CST) >= __atomic_load_n(&allowed, __ATOMIC_SEQ_CST)) win32_unlocked_sleep_ns(200000);
    int t = __atomic_load_n(&ticks, __ATOMIC_SEQ_CST);
    if (t >= 0) {
        test_keys((double)t / 64.0);
        if (freeze_at >= 0 && t >= freeze_at) {
            x86_log("[simtest] the timer thread stops at tick %d (NFSPC_TEST_FREEZE)\n", t);
            for (;;) win32_unlocked_sleep_ns(100000000);
        }
        if (getenv("NFSPC_TEST_DUMP") && !getenv("NFSPC_TEST_DUMP_TICKS") && t == 128) {   /* the game's data, raw */
            FILE *f = fopen(getenv("NFSPC_TEST_DUMP"), "wb");
            if (f) { fwrite(M + 0x5cb000u, 1, 0xf7000u, f); fclose(f); }
        }
        if (getenv("NFSPC_TEST_DUMP") && getenv("NFSPC_TEST_DUMP_TICKS")) {   /* the data and the heap at those ticks */
            for (const char *p = getenv("NFSPC_TEST_DUMP_TICKS"); *p;) {
                if (atoi(p) == t) {
                    char n[512];
                    snprintf(n, sizeof n, "%s.%d", getenv("NFSPC_TEST_DUMP"), t);
                    FILE *f = fopen(n, "wb");
                    if (f) { fwrite(M + 0x5cb000u, 1, 0xf7000u, f); fwrite(M + 0x20000000u, 1, x86_mem_top() - 0x20000000u, f); fclose(f); }
                }
                while (*p && *p != ',') p++;
                if (*p) p++;
            }
        }
        if (simlog && (t % 64 == 0 || simlog_all)) {
            uint32_t h = 2166136261u;
            if (range_lo < range_hi)
                for (uint32_t a = range_lo; a < range_hi; a++) h = (h ^ M[a]) * 16777619u;
            else                              /* each car's position (+0x330) and orientation (+0x364) */
                for (uint32_t i = 0; i < D_NCARS; i++) {
                    uint32_t car = rd32(D_CARS + 4 * i);
                    if (car < 0x20000000u || car + 0x1244u > x86_mem_top()) continue;
                    for (uint32_t a = car + 0x330; a < car + 0x33c; a++) h = (h ^ M[a]) * 16777619u;
                    for (uint32_t a = car + 0x364; a < car + 0x388; a++) h = (h ^ M[a]) * 16777619u;
                }
            if (range_lo < range_hi) x86_log("[sim] tick %d (step %u): hash %08x of %x-%x\n", t, rd32(D_STEP), h, range_lo, range_hi);
            else x86_log("[sim] tick %d (step %u): hash %08x of the cars\n", t, rd32(D_STEP), h);
        }
        __atomic_store_n(&ticks, t + 1, __ATOMIC_SEQ_CST);
    }
    ORIG(A_WORLD_TICK)(c);
    if (t >= 0) __atomic_add_fetch(&ticks_done, 1, __ATOMIC_SEQ_CST);
    /* lockstep, at a race's start: the clocks run on until the next tick samples the controls (the clock 3 modulo 4);
     * then the timer thread waits for the race's first frame. Runs reach a race at any phase of the clocks; this way
     * the frames that follow each run n ticks from the same phase. */
    else if (__atomic_load_n(&aligning, __ATOMIC_SEQ_CST) && rd32(D_CLOCK) % 4 == 3) {
        set_ticks(0);
        __atomic_store_n(&aligning, 0, __ATOMIC_SEQ_CST);
    }
}
