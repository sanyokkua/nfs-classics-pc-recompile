/* SPDX-License-Identifier: MIT
 * Need for Speed: High Stakes (PC, 1999): nfs4.exe of VEG's Modern Patch with the 3Dfx renderer VOODOO2A.DLL (EA's
 * THRASH interface over Glide 3) and the sound driver EACSND.DLL, both lifted as modules. */
#include "win32/win32.h"
#include "host/host.h"
#include "glide/glide.h"
#include "glide_settings.h"
#include "game.h"
#include "addr.h"

#include <string.h>

const char game_title[] = "Need for Speed: High Stakes (PC)", game_folder[] = "NFS";
/* VEG's Modern Patch: its renderer DLL is drivers\<ThrashDriver>\, chosen by nfs4.ini (nglide or glide3x: the same
 * VOODOO2A.DLL) */
const char game_exe[] = "nfs4.exe";
#define VOODOO2A_FILE "drivers\\glide3x\\voodoo2a.dll"
const char game_volume_label[] = "NFSHS";

/* ---- the gamepad from the first run. Player 1's 19 controls are dwords at 0x7be374 (player 2's at 0x7be3c0), the
 * same encoding as NFS3: 04 <scan code> 00 <char> (key), 02 <button> 00 j0 (button of joystick j: top nibble),
 * 01 <b> <a> <axis | j << 4> (axis). Slots (from the keyboard defaults and the Controls menu): 0 steer right, 1 steer
 * left, 2 gas, 3 brake, 4 handbrake, 5 shift up, 6 shift down, 7 camera, 8 horn (siren), 9 look behind, 10 reset,
 * 11 key S (not in the Controls menu), 12 lights, 13-18 keys , . N W J K (not in the menu). 0x4de360 (eax 0: player 1;
 * called with no config.dat and by the Controls menu's defaults) sets them: the keyboard, or with a joystick one of the
 * game's presets, which for our pad (DirectInput: left stick X/Y, LT Z, RT Rz, buttons in HOST_PAD order) steers,
 * accelerates and brakes with the left stick and puts lights on Start (our Esc). Then player 1 gets the layout below
 * instead (the same as the other ports): gas and brake on the triggers. Options > Controls changes it; config.dat keeps
 * it. */
enum { G_P1_CONTROLS = D_P1_CONTROLS };
static const uint32_t pad_controls[13] = {
    0x0080ff01, 0x007f0001,     /* steer: left stick X (the game's own preset) */
    0x0500ff01, 0x0200ff01,     /* gas RT, brake LT (0..255) */
    0x00000002, 0x00000502, 0x00000402,   /* handbrake A, shift up RB, shift down LB */
    0x00000302, 0x00000802, 0x00000202,   /* camera Y, horn left stick press, look behind X */
    0x00000602, 0x53001f04, 0x00000902,   /* reset Back, slot 11 the S key (as without a pad), lights right stick press */
};

static const HostControl controls[] = {
    { HOST_PAD_STICKS, "Steering", "Steers by degrees (the game sees an analog joystick)." },
    { HOST_PAD_RT, "Gas", "Accelerates by how far the trigger is pressed." },
    { HOST_PAD_LT, "Brake", "Brakes by how far the trigger is pressed." },
    { HOST_PAD_A, "Handbrake, accept in menus", "The Enter key in the game's menus." },
    { HOST_PAD_RB, "Shift up", "Gear up with manual shifting." },
    { HOST_PAD_LB, "Shift down", "Gear down with manual shifting." },
    { HOST_PAD_Y, "Change camera", "The next camera of the race." },
    { HOST_PAD_X, "Look behind", "Shows the road behind while it is held." },
    { HOST_PAD_LSTICK, "Horn, siren", "Press the left stick." },
    { HOST_PAD_RSTICK, "Lights", "Press the right stick." },
    { HOST_PAD_BACK, "Reset car", "Puts the car back on the road." },
    { HOST_PAD_B, "Back, pause", "The Esc key: goes back in menus, pauses a race." },
    { HOST_PAD_START, "Pause, back", "The Esc key as well." },
    { HOST_PAD_UP, "Menu up", "The arrow key." },
    { HOST_PAD_DOWN, "Menu down", "The arrow key." },
    { HOST_PAD_LEFT, "Menu left", "The arrow key." },
    { HOST_PAD_RIGHT, "Menu right", "The arrow key. The game's own Options > Controls also changes pad and keys (kept in its config.dat)." },
};

extern void ORIG(A_DEFAULT_CTRLS)(X86 *c);
void HOOK(A_DEFAULT_CTRLS)(X86 *c) {           /* the default controls (eax 0: player 1) */
    uint32_t player = c->r[EAX];
    ORIG(A_DEFAULT_CTRLS)(c);
    if (player != 0 || (rd32(G_P1_CONTROLS) & 0xf00000ffu) != 0x01) return;   /* not joystick 0's axis: no pad */
    memcpy(M + G_P1_CONTROLS, pad_controls, sizeof pad_controls);
    x86_log("[nfs4] default controls with a gamepad: triggers for gas and brake (Options > Controls changes them)\n");
}

extern const struct x86_fn_entry x86_functions_eacsnd[], x86_functions_voodoo2[];
extern const unsigned x86_function_count_eacsnd, x86_function_count_voodoo2;

void nfs4_render_setup(void);   /* render.c */

void game_setup(void) {
    glide_settings = SETTINGS, glide_settings_count = sizeof SETTINGS / sizeof *SETTINGS;
    nfs4_render_setup();
    static const char *const intro[] = { "EATUMBLE.MAD", "NFSTITLE.MAD", NULL }; win32_skip_intro_movies(intro);
    if (win32_load_module("EACSND.DLL", 0x10800000u, x86_functions_eacsnd, x86_function_count_eacsnd))
        x86_log("[nfs4] EACSND.DLL missing: no sound\n");
    if (win32_load_module(VOODOO2A_FILE, 0x10a00000u, x86_functions_voodoo2, x86_function_count_voodoo2))
        x86_fatal("VOODOO2A.DLL missing");
    /* what the game's setup writes. App Paths: the install folder (the game quits with "files are corrupted" without
     * it). 1.0: instLev 2 (full install: everything from the game folder), SrcDrive (the CD, a prefix for its data
     * folders), Language 0 (English; unset, the game reads a local it never set), Variant 0 (the retail edition; 4-6
     * are bundle editions with other texts; unset, the game aborts). The main key: the renderer DLL (EA's THRASH
     * interface), its device number and name (the game quits with "files are corrupted" without them). */
    static const char ver[] = "SOFTWARE\\Electronic Arts\\Need For Speed High Stakes\\1.0";
    const uint32_t full = 2, english = 0, retail = 0, first = 0;
    win32_reg_set_string("SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\NfsHs.exe", "Path", "C:\\NFS");
    win32_reg_set(ver, "instLev", 4, &full, 4);
    win32_reg_set_string(ver, "SrcDrive", "D:\\");
    win32_reg_set(ver, "Language", 4, &english, 4);
    win32_reg_set(ver, "Variant", 4, &retail, 4);
    static const char main_key[] = "SOFTWARE\\Electronic Arts\\Need For Speed High Stakes";
    win32_reg_set_string(main_key, "Thrash Driver", "voodoo2a.dll");
    win32_reg_set(main_key, "D3D Device", 4, &first, 4);
    win32_reg_set_string(main_key, "3D Device Description", "3Dfx Voodoo2");
    /* menus with the pad: A = Enter, B and Start = Esc, the d-pad = the arrows */
    host_pad_key(HOST_PAD_A, 0x0d);
    host_pad_key(HOST_PAD_B, 0x1b);
    host_pad_key(HOST_PAD_START, 0x1b);
    host_pad_key(HOST_PAD_UP, 0x26);
    host_pad_key(HOST_PAD_DOWN, 0x28);
    host_pad_key(HOST_PAD_LEFT, 0x25);
    host_pad_key(HOST_PAD_RIGHT, 0x27);
    host_controls(controls, (int)(sizeof controls / sizeof controls[0]));
}
