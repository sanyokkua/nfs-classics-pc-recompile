/* SPDX-License-Identifier: MIT
 * Porsche Unleashed: a player's controls go to the pad once. The game binds its controls to the joystick only when the
 * player picks Options > Controllers > default controller Gamepad and then "reset defaults"; a player starts on the
 * keyboard. After a player's save is loaded (0x4de9b0; on the next front-end frame, when its controls are set), if the
 * game lists a joystick and that player's accelerate is on the keyboard, the port does what "reset defaults" does with
 * Gamepad picked (0x51d1d0 with the joystick's device) for that player. The port's own file player/pad_switched.txt
 * keeps, a line each, "<save name> pending" (switched, the game has not saved it yet) or "<save name> saved". The game
 * writes the controls into the player's save only when it quits through its own exit (0x4deda0); a player switched in
 * a session closed otherwise still has the keyboard in the save and stays pending, so is switched again at the next
 * load. Once the game has saved a pending player, the line becomes "saved" and that player is never switched again:
 * Keyboard picked in Options stays. (A line with the name alone, from 0.1.1 dev builds, counts as pending.)
 *
 * Details: a new player starts with what the game thinks the computer can draw (0x44e370 to 0x44e670: processor speed,
 * memory, texture memory). The port answers as a fast computer. Up to 0.1.2 the answer was "slow", every detail at its
 * lowest; a player whose save still holds exactly those values is raised once, in the same way (player/details_raised.txt),
 * so a lower value picked afterwards stays. */
#include "win32/win32.h"
#include "host/host.h"
#include "addr.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#define A_LOAD_PLAYER 004de9b0        /* cdecl (name, slot files): loads a player's save; al = 1 when it was read */
#define A_SAVE_PLAYER 004deda0        /* cdecl (player name, ...): writes the player's save ("Saving for %s"); al = 1 when written */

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

/* the two things done once for a player, each with its own marker file */
enum { PAD, DETAILS, MARKERS };
static const char *marker_path(int what) {
    static const char *const file[MARKERS] = { "pad_switched.txt", "details_raised.txt" };
    static char p[1024];
    const char *d = host_dir("player");
    if (!d) return NULL;
    snprintf(p, sizeof p, "%s/%s", d, file[what]);
    return p;
}
/* the marker file: up to 64 players, each with its state */
enum { NOT_SWITCHED, PENDING, SAVED };
#define MAX_PLAYERS 64
static char names[MAX_PLAYERS][64];
static int states[MAX_PLAYERS], nplayers;
static void read_markers(int what) {
    const char *p = marker_path(what);
    FILE *f = p ? fopen(p, "r") : NULL;
    nplayers = 0;
    if (!f) return;
    char line[256];
    while (nplayers < MAX_PLAYERS && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *sp = strchr(line, ' ');
        if (sp) *sp++ = 0;
        if (!line[0] || strlen(line) >= sizeof names[0]) continue;
        snprintf(names[nplayers], sizeof names[0], "%s", line);
        states[nplayers++] = sp && strcmp(sp, "saved") == 0 ? SAVED : PENDING;
    }
    fclose(f);
}
static int write_markers(int what) {
    const char *p = marker_path(what);
    FILE *f = p ? fopen(p, "w") : NULL;
    if (!f) return 0;
    int ok = 1;
    for (int i = 0; i < nplayers; i++) ok &= fprintf(f, "%s %s\n", names[i], states[i] == SAVED ? "saved" : "pending") > 0;
    return fclose(f) == 0 && ok;
}
static int marker_state(int what, const char *name) {
    read_markers(what);
    for (int i = 0; i < nplayers; i++) if (strcmp(names[i], name) == 0) return states[i];
    return NOT_SWITCHED;
}
/* the save base name a pending marker has for a player name: the save routine gets the player's name ("KKK"), the load
 * its save's base name, the slot digit and the name ("1KKK") */
static const char *pending_for_player(int what, const char *player) {
    read_markers(what);
    for (int i = 0; i < nplayers; i++)
        if (states[i] == PENDING && names[i][0] >= '0' && names[i][0] <= '9' && strcasecmp(names[i] + 1, player) == 0)
            return names[i];
    return NULL;
}
static int set_marker(int what, const char *name, int state) {
    read_markers(what);
    int i = 0;
    while (i < nplayers && strcmp(names[i], name) != 0) i++;
    if (i == nplayers) {
        if (nplayers == MAX_PLAYERS) return 0;
        snprintf(names[nplayers++], sizeof names[0], "%s", name);
    }
    states[i] = state;
    return write_markers(what);
}

static char pending[64];                  /* a player's save just loaded (game thread) */

extern void ORIG(A_LOAD_PLAYER)(X86 *c);
void HOOK(A_LOAD_PLAYER)(X86 *c) {
    char name[64];
    read_name(rd32(c->r[ESP] + 4), name, sizeof name);
    ORIG(A_LOAD_PLAYER)(c);
    if ((c->r[EAX] & 0xff) == 1 && strcmp(name, S_DEFAULT) != 0) memcpy(pending, name, sizeof pending);
}

/* ---- the details: what the game picks for a fast computer with a 16-bit picture. The front end's variables point at these
 * options, and a race reads them when it is set up (0x44ed10) */
#define A_BEST_TEXTURES 0044e370
#define A_BEST_SKY      0044e410
#define A_BEST_EFFECTS  0044e480
#define A_BEST_CARS     0044e5f0      /* car detail and car chrome */
#define A_BEST_VIEW     0044e670
static void answer(X86 *c, uint32_t v) { c->r[EAX] = v; pop32(c); }
void HOOK(A_BEST_TEXTURES)(X86 *c) { answer(c, 2); }
void HOOK(A_BEST_SKY)(X86 *c) { answer(c, 2); }
void HOOK(A_BEST_EFFECTS)(X86 *c) { answer(c, 3); }
void HOOK(A_BEST_CARS)(X86 *c) { answer(c, 2); }
void HOOK(A_BEST_VIEW)(X86 *c) { answer(c, 3); }

/* each detail's front-end variable (its name in the program), the "slow" answer and the fast one */
static const struct { uint32_t name; int slow, fast; } details[] = {
    { 0x5da088, 0, 2 },               /* "Graphics.CarChrome" */
    { 0x5da074, 0, 2 },               /* "Graphics.CarDetail" */
    { 0x5da060, 0, 3 },               /* "Graphics.SpecialFX" */
    { 0x5da048, 0, 3 },               /* "Graphics.ViewDistance" */
    { 0x5d9ff0, 0, 2 },               /* "Graphics.TextureDetail" */
    { 0x5d9f74, 1, 2 },               /* "Graphics.SkyRendering" */
};
#define NDETAILS (sizeof details / sizeof details[0])
#define T_NUMBER 0x5d74b8u            /* the type 0x4e56d0 casts these variables to */
#define V_GET    0x28u                /* its virtual functions: the value; set the value (and the game's option with it) */
#define V_SET    0x2cu
static uint32_t method(X86 *c, uint32_t object, uint32_t slot, int n, const uint32_t *args) {
    uint32_t ecx = c->r[ECX];
    c->r[ECX] = object;
    uint32_t r = call(c, rd32(rd32(object) + slot), n, args);
    c->r[ECX] = ecx;
    return r;
}
static void raise_details(X86 *c, const char *name) {
    uint32_t v[NDETAILS];
    for (size_t i = 0; i < NDETAILS; i++) {
        uint32_t a[1] = { details[i].name }, b[5] = { call(c, F_VARIABLE, 1, a), 0, T_VARIABLE, T_NUMBER, 0 };
        v[i] = b[0] ? call(c, F_CAST, 5, b) : 0;
        if (!v[i] || (int)method(c, v[i], V_GET, 0, NULL) != details[i].slow) return;
    }
    int state = marker_state(DETAILS, name);
    if (state == SAVED || (state != PENDING && !set_marker(DETAILS, name, PENDING))) return;
    for (size_t i = 0; i < NDETAILS; i++) {
        uint32_t a[1] = { (uint32_t)details[i].fast };
        method(c, v[i], V_SET, 1, a);
    }
    x86_log("[details] player save %s: details raised from the lowest to the highest\n", name);
}

/* a front-end frame (simtest.c's frame hook, outside races; game thread) */
void nfs5_pad_frame(X86 *c) {
    if (!pending[0]) return;
    int kind = accel_kind(c);
    if (kind < 0) return;                 /* the controls are not set yet */
    char name[64];
    memcpy(name, pending, sizeof name);
    pending[0] = 0;
    if (name[0]) raise_details(c, name);
    int dev = joystick_device(c);
    int state = marker_state(PAD, name);
    if (dev < 0 || kind != (int)BIND_KEY || !name[0] || state == SAVED) return;
    if (state != PENDING && !set_marker(PAD, name, PENDING)) {
        x86_log("[pad] %s: the port's player folder cannot be written; controls left\n", name);
        return;
    }
    uint32_t a[1] = { (uint32_t)dev };
    call(c, F_DEFAULTS, 1, a);
    x86_log("[pad] player save %s: controls set to the pad (the game's reset defaults for Gamepad)%s; accelerate %s\n",
            name, state == PENDING ? " again: the game had not saved them" : "",
            accel_kind(c) == (int)BIND_KEY ? "still on the keyboard" : "on the pad");
}

/* the game wrote a player's save: a pending change is now in it (or the player's own later choice) */
extern void ORIG(A_SAVE_PLAYER)(X86 *c);
void HOOK(A_SAVE_PLAYER)(X86 *c) {
    char name[64];
    read_name(rd32(c->r[ESP] + 4), name, sizeof name);
    ORIG(A_SAVE_PLAYER)(c);
    if ((c->r[EAX] & 0xff) != 1 || !name[0]) return;
    for (int what = 0; what < MARKERS; what++) {
        const char *save = pending_for_player(what, name);
        if (!save) continue;
        char s[64];
        snprintf(s, sizeof s, "%s", save);
        int ok = set_marker(what, s, SAVED);
        x86_log("[%s] player %s saved by the game (%s): the change is kept%s\n", what == PAD ? "pad" : "details", name, s,
                ok ? "" : " (marker not written)");
    }
}
