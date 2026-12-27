/* SPDX-License-Identifier: MIT
 * NFS III: Fast loading (the overlay's Graphics section; settings.ini key NFSPC_FAST_LOADING).
 *
 * Most of a race's loading time on this port is not loading: after RACE, 0x4109d0 (the menu music's stop, called on
 * leaving the menus) fades the music stream to volume 0 over 100 audio ticks (0x4e7470(eax = 100, edx = 0) at
 * 0x4109f7) and waits for the stream to end (0x4e74f0 polled, 0x4e7630 runs the timed tasks). A profile of the load
 * (`sample`, title -> race, 1x) put about 1.25 s of the 1.6 s there and about 0.1 s in reading and unpacking files.
 * On: that fade is 8 ticks (about 0.1 s), so the music stops quickly and the load screen goes. Nothing else changes.
 * Tests: NFSPC_FAST_LOAD=0|1 overrides the row at start. */
#include "win32/win32.h"
#include "host/host.h"

#include <stdlib.h>

enum { FADE_CALL_RET = 0x4109fc, FAST_FADE = 8 };

static int fast = 1;

extern void orig_f_004e7470(X86 *c);
void nfs3_lockstep_seed(X86 *c);    /* simtest.c: a fixed rand() for a test race */
void f_004e7470(X86 *c) {           /* set a stream's volume over eax ticks (edx: the volume, 0..127) */
    if (rd32(c->r[ESP]) == FADE_CALL_RET) {
        nfs3_lockstep_seed(c);
        if (fast && c->r[EAX] > FAST_FADE) c->r[EAX] = FAST_FADE;
    }
    orig_f_004e7470(c);
}

static const char *const choices[] = { "Off", "On" };
static const char *const values[] = { "0", "1" };
static void apply(int choice, int at_start) {
    if (at_start && getenv("NFSPC_FAST_LOAD")) return;
    fast = choice != 0;
}

void nfs3_loading_setup(void) {
    if (getenv("NFSPC_FAST_LOAD")) fast = atoi(getenv("NFSPC_FAST_LOAD")) != 0;
    static const OverlayRow row = {
        .section = OV_GRAPHICS, .group = "Races", .label = "Fast Loading",
        .what = "Leaving the menus, the game fades its music out for about a second and only then loads. On: the fade takes about 0.1 s.",
        .see = "Races and movies start about a second sooner.", .risk = "None; only the music's fade is shorter.",
        .choices = choices, .n = 2, .def = 1, .key = PC_VAR("FAST_LOADING"), .values = values, .apply = apply
    };
    host_add_row(&row);
}
