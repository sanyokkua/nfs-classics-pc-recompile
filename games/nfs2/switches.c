/* SPDX-License-Identifier: MIT
 * NFS2 SE: the game's own race keys F1-F10 as overlay rows (section Tweaks).
 *
 * In a race the game reads its keys into action bits: the timer (0x45a060) turns the key table into one word per tick
 * (a ring of 32 at 0x510618, bit n = the binding at 0x510700 + 4 n), and each race step tests a bit against the step
 * before (0x459e90 with edge 1: pressed in this step, not in the one before). The function keys are bound to these
 * actions, each with its own handler in the race loop (0x4702d1..0x470399) and its own value:
 *   F1  0x0b rain               0x4d3118 (1 on; only on a track with rain, [0x508674])
 *   F2  0x0a car detail         0x510018 (0 high, 1 low)
 *   F3  0x0d view distance      0x50f570 (0 far, 1, 2 near; F3 steps 0 -> 1 -> 2 -> 0)
 *   F4  0x0e horizon            0x4ec9b8 bit 0 (0 on, 1 off)
 *   F5  0x12 HUD (player 1)     0x50fde0 shown, 0x50fdb0 full (F5 steps full -> part -> off -> full)
 *   F7  0x11 rear-view mirror   0x50fe24 (1 on; not in the cockpit view or split screen)
 *   F8  0x16 music              0x4d3834 (1 on)
 *   F9  0x15 sound effects      0x4d3835 (1 on)
 *   F10 0x09 brightness         0x4d2b34 (the Glide gamma, float 1.0 .. 2.3 in steps of 0.1; F10 up, wraps to 1.0)
 * The game sets rain, HUD, mirror, music and sound effects again when a race starts (as with the keys). Car detail, view
 * distance and horizon stay: the race's end (0x470b9e) copies them into the options (0x510ca0..0x510ca2, config.dat);
 * the brightness is the game's own value for the whole run (its Options > Graphics brightness).
 *
 * A row shows the game's value. Changing it presses that key's action the way a key does: the bit goes into the newest
 * tick's word (the game reads it in the step of that tick), then nothing until that step has run, then again until the
 * game's value is the chosen one (F3, F5 and F10 step through their values). Outside a race the choice waits for the
 * next race. Nothing changes the simulation: these handlers draw and play differently only.
 *
 * NFSPC_TEST_SWITCH="<race seconds>:<row>=<choice>;..." (test aid): sets a row at that race time (the race clock of
 * NFSPC_KEYS R entries), e.g. "20:rain=0;24:hud=2"; rows: rain detail view horizon hud mirror music sfx brightness. */
#include "win32/win32.h"
#include "host/host.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define TICK 0x51080cu          /* the 32.5 Hz tick count */
#define STEP 0x53ed1cu          /* the race loop's step count */
#define RING 0x510618u          /* the action words, one per tick (32) */

static float gamma_now(void) { float f; uint32_t v = rd32(0x4d2b34); memcpy(&f, &v, 4); return f; }

static int get_rain(void) { return rd32(0x4d3118) != 0; }
static int get_detail(void) { return rd32(0x510018) == 0; }
static int get_view(void) { uint32_t v = rd32(0x50f570); return v > 2 ? 2 : 2 - (int)v; }
static int get_horizon(void) { return !(M[0x4ec9b8] & 1); }
static int get_hud(void) { return !rd32(0x50fde0) ? 0 : rd32(0x50fdb0) ? 2 : 1; }
static int get_mirror(void) { return rd32(0x50fe24) != 0; }
static int get_music(void) { return M[0x4d3834] != 0; }
static int get_sfx(void) { return M[0x4d3835] != 0; }
static int get_brightness(void) {
    int k = (int)lrintf((gamma_now() - 1.0f) * 10);
    return k < 0 ? 0 : k > 13 ? 13 : k;
}

static const char *const off_on[] = { "Off", "On" };
static const char *const detail_choices[] = { "Low", "High" };
static const char *const view_choices[] = { "Near", "Middle", "Far" };
static const char *const hud_choices[] = { "Off", "Part", "Full" };
static const char *const brightness_choices[] = { "1.0", "1.1", "1.2", "1.3", "1.4", "1.5 (the game's start)", "1.6",
                                                  "1.7", "1.8", "1.9", "2.0", "2.1", "2.2", "2.3" };

typedef struct {
    const char *name, *label, *key, *help;
    int action;
    const char *const *choices;
    int n;
    int def;                            /* the game's own start value */
    int (*get)(void);
    int per_race;                       /* the game sets it again when a race starts */
} Switch;

static const Switch sw[] = {
    { "rain", "Rain", "F1", "Rain and its sky on a track that has rain (the overlay keeps F1 for itself).", 0x0b, off_on, 2, 1, get_rain, 1 },
    { "detail", "Car Detail", "F2", "Low draws the cars with fewer polygons.", 0x0a, detail_choices, 2, 1, get_detail, 0 },
    { "view", "View Distance", "F3", "How far ahead the road is drawn.", 0x0d, view_choices, 3, 2, get_view, 0 },
    { "horizon", "Horizon", "F4", "The horizon picture behind the track.", 0x0e, off_on, 2, 1, get_horizon, 0 },
    { "hud", "HUD", "F5", "The dashboard: speed, map and race standing (Part keeps the essentials).", 0x12, hud_choices, 3, 2, get_hud, 1 },
    { "mirror", "Rear-View Mirror", "F7", "The mirror at the top of the picture (not in the cockpit view).", 0x11, off_on, 2, 1, get_mirror, 1 },
    { "music", "Music", "F8", "The race music.", 0x16, off_on, 2, 1, get_music, 1 },
    { "sfx", "Sound Effects", "F9", "Engines, tyres and crashes.", 0x15, off_on, 2, 1, get_sfx, 1 },
    { "brightness", "Game Brightness", "F10", "The game's own brightness (its Glide gamma); the Brightness row under Graphics acts on "
      "the finished picture on top of it.", 0x09, brightness_choices, 14, 5, get_brightness, 0 },
};
enum { NSW = sizeof sw / sizeof sw[0] };

extern int nfs2_in_race;                    /* simtest.c */
static volatile int want[NSW] = { -1, -1, -1, -1, -1, -1, -1, -1, -1 };  /* the chosen value, until the game has it */
static int tries[NSW];
static uint32_t pressed_tick = 0xffffffffu; /* the tick a bit went into; nothing more until its step has run */

static int value(int i) { return want[i] >= 0 ? want[i] : sw[i].get(); }
static void choose(int i, int c) {
    if (c < 0 || c >= sw[i].n) return;
    tries[i] = 0;
    want[i] = c;
}

#define ROW(i) \
    static int get_##i(void) { return value(i); } \
    static void set_##i(int c) { choose(i, c); }
ROW(0) ROW(1) ROW(2) ROW(3) ROW(4) ROW(5) ROW(6) ROW(7) ROW(8)
static int (*const getters[NSW])(void) = { get_0, get_1, get_2, get_3, get_4, get_5, get_6, get_7, get_8 };
static void (*const setters[NSW])(int) = { set_0, set_1, set_2, set_3, set_4, set_5, set_6, set_7, set_8 };

/* NFSPC_TEST_SWITCH entries not yet applied */
static const char *test_next;
static void test_switch(double race_s) {
    while (test_next && *test_next) {
        double at = atof(test_next);
        if (at > race_s) return;
        const char *colon = strchr(test_next, ':'), *end = strchr(test_next, ';');
        if (!end) end = test_next + strlen(test_next);
        const char *eq = colon ? memchr(colon, '=', (size_t)(end - colon)) : NULL;
        if (colon && eq)
            for (int i = 0; i < NSW; i++)
                if (strlen(sw[i].name) == (size_t)(eq - colon - 1) && !memcmp(sw[i].name, colon + 1, (size_t)(eq - colon - 1))) {
                    x86_log("[switch] test: race %.2f s %s=%d\n", race_s, sw[i].name, atoi(eq + 1));
                    choose(i, atoi(eq + 1));
                }
        test_next = *end ? end + 1 : end;
    }
}

/* the timer has just written the newest tick's word (simtest.c, f_0045a060) */
void nfs2_switches_tick(double race_s) {
    if (!nfs2_in_race) { pressed_tick = 0xffffffffu; return; }
    test_switch(race_s);
    uint32_t tick = rd32(TICK), step = rd32(STEP);
    if (pressed_tick != 0xffffffffu && (step <= pressed_tick || tick < pressed_tick + 2)) return;
    pressed_tick = 0xffffffffu;
    for (int i = 0; i < NSW; i++) {
        if (want[i] < 0) continue;
        int now = sw[i].get();
        if (now == want[i]) {
            x86_log("[switch] %s %s (%s)\n", sw[i].label, sw[i].choices[now], sw[i].key);
            want[i] = -1;
            continue;
        }
        if (tries[i]++ >= sw[i].n + 2) {    /* the game does not take it here (no rain on this track, the cockpit view) */
            x86_log("[switch] %s stays %s: the game does not change it now\n", sw[i].label, sw[i].choices[now]);
            want[i] = -1;
            continue;
        }
        uint32_t w = RING + (tick & 31) * 4;
        wr32(w, rd32(w) | 1u << sw[i].action);
        pressed_tick = tick;
        return;                             /* one key at a time */
    }
}

void nfs2_switches_setup(void) {
    test_next = getenv("NFSPC_TEST_SWITCH");
    static OverlayRow rows[NSW];
    static char help[NSW][320];
    for (int i = 0; i < NSW; i++) {
        snprintf(help[i], sizeof help[i], "%s The game's %s key; %s", sw[i].help, sw[i].key,
                 sw[i].per_race ? "the game sets it back when a race starts." : "it stays for the next races.");
        rows[i] = (OverlayRow){ .section = OV_TWEAKS, .group = "Race keys", .label = sw[i].label, .what = help[i],
                                .see = "Races, at once (chosen in a menu: from the next race).", .risk = "None.",
                                .choices = sw[i].choices, .n = sw[i].n, .def = sw[i].def, .get = getters[i], .set = setters[i] };
        host_add_row(&rows[i]);
    }
}
