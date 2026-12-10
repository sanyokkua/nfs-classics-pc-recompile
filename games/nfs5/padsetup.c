/* SPDX-License-Identifier: GPL-3.0-or-later
 * Porsche Unleashed: a player's controls go to the pad once. The game binds its controls to the joystick only when the
 * player picks Options > Controllers > default controller Gamepad and then "reset defaults"; a player starts on the
 * keyboard. After a player's save is loaded (0x4de9b0; on the next front-end frame, when its controls are set), if the
 * game lists a joystick and that player's accelerate is on the keyboard, the port does what "reset defaults" does with
 * Gamepad picked (0x51d1d0 with the joystick's device) once for that player and writes the player's save name in the
 * port's own file player/pad_switched.txt. A player in that file is never
 * switched again (Keyboard picked again in Options stays). The game saves the controls in the player's save as usual
 * (when it quits). */
#include "../../runtime/win32/win32.h"
#include "../../runtime/host/host.h"
#include "addr.h"

#include <stdio.h>
#include <string.h>

#define A_LOAD_PLAYER 004de9b0        /* cdecl (name, slot files): loads a player's save; al = 1 when it was read */

/* the game's own routines (cdecl) */
#define F_VARIABLE     0x4b7ab0u      /* (name) -> a front-end variable */
#define F_CAST         0x5a134bu      /* __RTDynamicCast(p, 0, from, to, 0) */
#define T_VARIABLE     0x5cd6a8u      /* the type descriptors 0x51d1d0 casts with */
#define T_INPUT        0x5dd488u
#define S_ACCEL        0x5dd71cu      /* "Controller.Accel" */
#define F_DEVICES      0x51f050u      /* () -> the number of devices the Controllers page lists */
#define F_IS_JOYSTICK  0x51f080u      /* (device) -> 1 for a joystick */
#define F_DEFAULTS     0x51d1d0u      /* (device) -> every control to that device's defaults ("reset defaults") */
#define BIND_KEY       3u             /* an input variable's binding (+0x14): kind 3 a key, 1 a joystick axis or button */
#define S_DEFAULT      "XXDefXX"      /* the game's default player (no player of its own) */

static uint32_t call(X86 *c, uint32_t fn, int n, const uint32_t *args) {
    uint32_t saved[8];
    memcpy(saved, c->r, sizeof saved);
    for (int i = n - 1; i >= 0; i--) push32(c, args[i]);
    push32(c, 0);                             /* the return address (the lifted ret pops it) */
    x86_lookup(fn)(c);
    uint32_t r = c->r[EAX];
    memcpy(c->r, saved, sizeof saved);
    return r;
}

static void read_name(uint32_t a, char *out, size_t n) {
    size_t i = 0;
    for (; i + 1 < n && M[a + i]; i++) out[i] = (char)M[a + i];
    out[i] = 0;
}

/* the first joystick the Controllers page lists, or -1 */
static int joystick_device(X86 *c) {
    int n = (int)call(c, F_DEVICES, 0, NULL);
    for (int i = 0; i < n; i++) {
        uint32_t a[1] = { (uint32_t)i };
        if (call(c, F_IS_JOYSTICK, 1, a) & 0xff) return i;
    }
    return -1;
}

/* the kind of accelerate's binding, or -1 while the variable is not there */
static int accel_kind(X86 *c) {
    uint32_t a[1] = { S_ACCEL };
    uint32_t v = call(c, F_VARIABLE, 1, a);
    if (!v) return -1;
    uint32_t b[5] = { v, 0, T_VARIABLE, T_INPUT, 0 };
    uint32_t in = call(c, F_CAST, 5, b);
    return in ? (int)rd32(in + 0x14) : -1;
}

static const char *marker_path(void) {
    static char p[1024];
    const char *d = host_dir("player");
    if (!d) return NULL;
    snprintf(p, sizeof p, "%s/pad_switched.txt", d);
    return p;
}
static int switched_before(const char *name) {
    const char *p = marker_path();
    FILE *f = p ? fopen(p, "r") : NULL;
    if (!f) return 0;
    char line[256];
    int found = 0;
    while (!found && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        found = strcmp(line, name) == 0;
    }
    fclose(f);
    return found;
}
static int mark_switched(const char *name) {
    const char *p = marker_path();
    FILE *f = p ? fopen(p, "a") : NULL;
    if (!f) return 0;
    int ok = fprintf(f, "%s\n", name) > 0;
    return fclose(f) == 0 && ok;
}

static char pending[64];                  /* a player's save just loaded (game thread) */

extern void ORIG(A_LOAD_PLAYER)(X86 *c);
void HOOK(A_LOAD_PLAYER)(X86 *c) {
    char name[64];
    read_name(rd32(c->r[ESP] + 4), name, sizeof name);
    ORIG(A_LOAD_PLAYER)(c);
    if ((c->r[EAX] & 0xff) == 1 && strcmp(name, S_DEFAULT) != 0) memcpy(pending, name, sizeof pending);
}

/* a front-end frame (simtest.c's frame hook, outside races; game thread) */
void nfs5_pad_frame(X86 *c) {
    if (!pending[0]) return;
    int kind = accel_kind(c);
    if (kind < 0) return;                 /* the controls are not set yet */
    char name[64];
    memcpy(name, pending, sizeof name);
    pending[0] = 0;
    int dev = joystick_device(c);
    if (dev < 0 || kind != (int)BIND_KEY || !name[0] || switched_before(name)) return;
    if (!mark_switched(name)) { x86_log("[pad] %s: the port's player folder cannot be written; controls left\n", name); return; }
    uint32_t a[1] = { (uint32_t)dev };
    call(c, F_DEFAULTS, 1, a);
    x86_log("[pad] player save %s: controls set to the pad once (the game's reset defaults for Gamepad); accelerate %s\n",
            name, accel_kind(c) == (int)BIND_KEY ? "still on the keyboard" : "on the pad");
}
