/* SPDX-License-Identifier: MIT
 * Need for Speed II: Special Edition (PC, 1997): the 3D-card build NFS2SEA.EXE.
 *
 * install.win (the installer's output, read from the current directory at start; missing = "you must first install
 * it"): line 1 the language, line 2 "local", then one line per data folder: an install level digit and two flags, then
 * the folder. The disc's template INSTALL.NFS gives music (GameData\Audio\pc) and movies (FeData\pc\movies) level 3,
 * read from the CD; an installed copy has 2 for both. The whole disc is in the game folder here (and the runtime
 * serves it as the CD too), so everything is written as installed. */
#include "win32/win32.h"
#include "host/host.h"
#include "game.h"
#include "glide/glide.h"
#include "glide_settings.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

const char game_title[] = "Need for Speed II SE (PC)", game_exe[] = "NFS2SEA.EXE", game_folder[] = "NFS";
const char game_volume_label[] = "NFSIISE";

static const char install_win[] =
    "4nnenglish\r\n4nnlocal\r\n"
    "0rn.\\GameData\\Sim\\AI\\\r\n1rn.\\GameData\\Sim\\CarData\\\r\n0rn.\\GameData\\Sim\\AiCarDt\\\r\n"
    "3rn.\\GameData\\Sim\\AiCarDt\\Work\\\r\n3rn.\\GameData\\Tracks\\pc\\\r\n3rn.\\GameData\\Tracks\\se\\\r\n"
    "0rn.\\GameData\\TmpTrk\\\r\n0rn.\\GameData\\Tracks\\Data\\pc\\\r\n0rn.\\GameData\\Tracks\\Speeds\\\r\n"
    "3nn.\\GameData\\Tracks\\Speeds\\Work\\\r\n1rn.\\GameData\\CarModel\\pc\\\r\n1rn.\\GameData\\Render\\pc\\\r\n"
    "1rn.\\GameData\\DashHud\\pc\\\r\n2rn.\\GameData\\Audio\\pc\\\r\n2rn.\\GameData\\Audio\\SFX\\pc\\\r\n"
    "0rn.\\GameData\\Prefs\\pc\\\r\n0rn.\\GameData\\Force\\\r\n0rn.\\GameData\\Pause\\\r\n1rn.\\FeData\\pc\\art\\\r\n"
    "1rn.\\FeData\\pc\\text\\\r\n1rn.\\FeData\\pc\\text\\\r\n0rn.\\FeData\\pc\\save\\\r\n0rn.\\FeData\\pc\\stats\\\r\n"
    "0rn.\\FeData\\pc\\config\\\r\n3nl.\\FeData\\pc\\audio\\\r\n2nn.\\FeData\\pc\\Art\\Slides\\\r\n"
    "2nn.\\FeData\\pc\\Art\\Track\\\r\n2nn.\\FeData\\pc\\movies\\\r\n0rn.\\FeData\\pc\\stats\\prh\\\r\n\r\n";

static void write_if_missing(const char *path, const void *data, size_t n) {
    struct stat st;
    if (!stat(path, &st)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { x86_log("[nfs2] cannot write %s\n", path); return; }
    fwrite(data, 1, n, f);
    fclose(f);
    x86_log("[nfs2] wrote %s\n", path);
}

/* EACSND.DLL (the game's sound driver: DirectSound behind six Watcom register-call entry points) is lifted as a
 * second module at 0x10800000 (its preferred base is the executable's) */
extern const struct x86_fn_entry x86_functions_eacsnd[];
extern const unsigned x86_function_count_eacsnd;

/* ---- the gamepad from the first run. The options (FeData\pc\config\config.dat, 684 bytes, a 16-bit check in its first
 * word) are a copy of the block at 0x510b70; the game writes it itself when a race starts. Player 1's ten controls are
 * at +0x6c, four bytes each, in this order: steer left, steer right, accelerate, brake, look behind, camera, handbrake,
 * horn, shift up, shift down. A control is 04 <scan code> 00 <char> (keyboard), 02 <button> 00 00 (joystick button) or
 * 01 <full> <threshold> <axis> (joystick axis on the game's 0..255 scale; axes X 0, Y 1, Z 2, Rz 3). +0x36, +0x38 and
 * +0x39 are the steering, gas and brake ramps (1 for keys, 0 for analog). These are the bytes the game's own Controls >
 * Setup writes when each control is re-mapped on our pad (left stick X, RT = Rz, LT = Z, A, RB, LB, Y, X, left stick
 * press). When the save folder has no config.dat yet and a pad is present, they replace the keyboard defaults; once the game has
 * written config.dat, it is the player's (Controls > Setup changes it). */
enum { G_CONFIG = 0x510b70 };
static const uint8_t pad_controls[40] = {
    0x01, 0x00, 0x68, 0x00,  0x01, 0xff, 0x98, 0x00,  0x01, 0xec, 0x14, 0x03,  0x01, 0xec, 0x14, 0x02,
    0x02, 0x02, 0x00, 0x00,  0x02, 0x03, 0x00, 0x00,  0x02, 0x00, 0x00, 0x00,  0x02, 0x08, 0x00, 0x00,
    0x02, 0x05, 0x00, 0x00,  0x02, 0x04, 0x00, 0x00 };

/* what each pad control does: the pad as pad_controls sets it on the first run, and the menu keys (host_pad_key below) */
static const HostControl controls[] = {
    { HOST_PAD_STICKS, "Steering", "Steers by degrees. The game's own Options > Controls > Setup changes what the pad and the keys do; "
      "it keeps that in its config.dat. This layout is set on the first run with a pad." },
    { HOST_PAD_RT, "Gas", "Accelerates by how far the trigger is pressed." },
    { HOST_PAD_LT, "Brake", "Brakes by how far the trigger is pressed." },
    { HOST_PAD_A, "Handbrake, accept in menus", "Also the Enter key, which chooses in the game's menus." },
    { HOST_PAD_RB, "Shift up", "Gear up with manual shifting." },
    { HOST_PAD_LB, "Shift down", "Gear down with manual shifting." },
    { HOST_PAD_Y, "Change view", "The next camera in a race." },
    { HOST_PAD_X, "Look behind", "Shows the road behind the car." },
    { HOST_PAD_LSTICK, "Horn", "Press the left stick." },
    { HOST_PAD_B, "Back, pause", "The Esc key: goes back in menus, pauses a race." },
    { HOST_PAD_START, "Pause, back", "The Esc key as well." },
    { HOST_PAD_UP, "Menu up", "The arrow key." },
    { HOST_PAD_DOWN, "Menu down", "The arrow key." },
    { HOST_PAD_LEFT, "Menu left", "The arrow key." },
    { HOST_PAD_RIGHT, "Menu right", "The arrow key." },
};

extern void orig_f_00408720(X86 *c);
void f_00408720(X86 *c) {
    char path[1300];
    struct stat st;
    snprintf(path, sizeof path, "%s/FeData/pc/config/config.dat", win32_save_dir);
    int first = stat(path, &st) != 0;   /* the disc's CONFIG.DAT (676 bytes, an older layout) is refused by the game */
    orig_f_00408720(c);
    HostJoy j = {0};
    host_joystick(0, &j);
    if (!first || !j.present) return;
    memcpy(M + G_CONFIG + 0x6c, pad_controls, sizeof pad_controls);
    M[G_CONFIG + 0x36] = M[G_CONFIG + 0x38] = M[G_CONFIG + 0x39] = 0;
    x86_log("[nfs2] first run with a gamepad: player 1 drives with the pad (Options > Controls > Setup changes it)\n");
}

/* ---- the intro movie. The front end's first run (0x4081d2) plays titleav.dct through the movie player (0x422830, eax:
 * the file name, 0x4c62a0) between freeing and re-making the menu music's buffer (0x474700, 0x474e80), then shows the
 * title picture. The shared "Skip Logo Movies" row On
 * returns from the player for that file only: the same as a player's Esc at its first picture. The car showcase movies
 * and the attract demos still play. The other build of NFS2SEA.EXE (game.json "variants", NFS2_NO_INTRO) never plays
 * the intro: no row there. Each movie's playing time is logged (the FMV check, PORTING-nfs2.md);
 * NFSPC_TEST_MOVIES="f355av.dct,..." plays those first, in the intro's place (test aid: the showcase menu is greyed
 * in this build). */
extern void orig_f_00422830(X86 *c);
static void play_movie(X86 *c) {
    char name[64] = "";
    for (int k = 0; k < 63 && M[c->r[EAX] + k]; k++) name[k] = (char)M[c->r[EAX] + k];
    uint64_t t0 = host_ticks_ns(), f0 = host_frames();
    orig_f_00422830(c);
    x86_log("[nfs2] movie %s: %.2f s, %llu frames shown\n", name, (host_ticks_ns() - t0) / 1e9,
            (unsigned long long)(host_frames() - f0));
}
void f_00422830(X86 *c) {
    if (win32_skip_intro() && c->r[EAX] == 0x4c62a0) {
        x86_log("[nfs2] intro movie skipped\n");
        c->r[ESP] += 4;                               /* the return address, as the player's ret pops it */
        return;
    }
    const char *list = c->r[EAX] == 0x4c62a0 ? getenv("NFSPC_TEST_MOVIES") : NULL;
    for (; list && *list; list += strcspn(list, ",") + (list[strcspn(list, ",")] == ',')) {   /* test: these first */
        static uint32_t buf;
        if (!buf) buf = x86_alloc(64, 16);
        size_t n = strcspn(list, ",");
        if (n > 63) n = 63;
        memcpy(M + buf, list, n);
        M[buf + n] = 0;
        uint32_t r[8];
        memcpy(r, c->r, sizeof r);
        c->r[EAX] = buf;
        push32(c, rd32(r[ESP]));                       /* a return address for the player's ret */
        play_movie(c);
        memcpy(c->r, r, sizeof r);
    }
    play_movie(c);
}
void nfs2_render_setup(void);   /* render.c */
void nfs2_switches_setup(void); /* switches.c: the game's F-keys as overlay rows */

void game_setup(void) {
    glide_settings = SETTINGS, glide_settings_count = sizeof SETTINGS / sizeof *SETTINGS;
    nfs2_render_setup();
    nfs2_switches_setup();
    glide_pace = 1;             /* menus and the pause at most 60 a second, as on a Voodoo (simtest.c: off in races) */
    if (win32_load_module("EACSND.DLL", 0x10800000u, x86_functions_eacsnd, x86_function_count_eacsnd))
        x86_log("[nfs2] EACSND.DLL missing: no sound\n");
    char file[1300];
    snprintf(file, sizeof file, "%s/install.win", win32_save_dir);
    write_if_missing(file, install_win, sizeof install_win - 1);
    /* menus with the pad: A = Enter, B and Start = Esc (also the pause menu in a race), the d-pad = the arrows */
    host_pad_key(HOST_PAD_A, 0x0d);
    host_pad_key(HOST_PAD_B, 0x1b);
    host_pad_key(HOST_PAD_START, 0x1b);
    host_pad_key(HOST_PAD_UP, 0x26);
    host_pad_key(HOST_PAD_DOWN, 0x28);
    host_pad_key(HOST_PAD_LEFT, 0x25);
    host_pad_key(HOST_PAD_RIGHT, 0x27);
    host_controls(controls, (int)(sizeof controls / sizeof controls[0]));
#ifndef NFS2_NO_INTRO
    static const char *const none[] = { NULL };     /* with the file missing the game stops ("MOVIE FILE NOT FOUND"): the hook on the player skips it */
    win32_skip_intro_movies(none);
#endif
}
