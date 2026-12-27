/* SPDX-License-Identifier: MIT
 * Need for Speed III: Hot Pursuit (PC, 1998): NFS3.EXE with the 3Dfx Voodoo 2 renderer VOODOO2A.DLL (EA's THRASH
 * interface over Glide 2.x, drawn by the kit's glide layer) and the sound driver EACSND.DLL, both lifted as modules. */
#include "win32/win32.h"
#include "game.h"
#include "host/host.h"
#include "glide/glide.h"
#include "glide_settings.h"

#include <string.h>
#include <sys/stat.h>

const char game_title[] = "Need for Speed III Hot Pursuit (PC)";
#ifdef NFS3_MODERN_PATCH
/* VEG's Modern Patch (game.json "variants"): the CD's NFS3.EXE patched in place (nfs3.ini, its own data
 * folders instead of install.win); its renderer DLL is drivers\<ThrashDriver>\voodoo2a.dll, chosen by nfs3.ini (nglide,
 * glide3x and dgvoodoo hold the same file: a lifted module is found by its file name) */
const char game_exe[] = "nfs3.exe";
#define EACSND_FILE "eacsnd.dll"
#define VOODOO2A_FILE "drivers\\glide3x\\voodoo2a.dll"
#else
const char game_exe[] = "NFS3.EXE";
#define EACSND_FILE "EACSND.DLL"
#define VOODOO2A_FILE "VOODOO2A.DLL"
#endif
const char game_folder[] = "NFS";       /* as 0.1.x, whatever the game */
const char game_volume_label[] = "NFS3";

/* install.win (the installer's output, read from the current directory at start, 0x4a6e10; up to 40 lines of 128
 * bytes kept at 0x7a2634): line 0 the language (english, german, french, spanish, italian, swedish), line 1 the install
 * type: "remote" (stored obfuscated at 0x55fdc0, each byte - 13) never asks for the CD (0x4b62a0) but also never
 * plays the title movie (0x6fbb54, checked at 0x47312b); any other type looks for NFS3.EXE on a CD-ROM drive, which
 * the runtime's D: (the game folder) is, so "local" is written. Line 2 a writable folder (temp.mus);
 * lines 3-24 the data folders in the order the code uses them (line 3 tracks TRK%03x, 6 render\pc cop and cone models,
 * 7 dashhud, 8 audio\pc music, 9 audio\sfx IPspch, 10 the language's speech (audio\speech\english), 15 fedata\art, 18 save, 19 stats records.dat ...; the same list
 * as a later third-party patch's built-in defaults); line 25 the movies folder the CPU-speed check plays from
 * (0x496104). The whole disc is in the game folder here. */
static const char install_win[] =
    "english\r\nlocal\r\n.\\\r\n"
    ".\\gamedata\\tracks\\\r\n.\\gamedata\\tracks\\tutor\\\r\n.\\gamedata\\carmodel\\\r\n"
    ".\\gamedata\\render\\pc\\\r\n.\\gamedata\\dashhud\\\r\n.\\gamedata\\audio\\pc\\\r\n"
    ".\\gamedata\\audio\\sfx\\\r\n.\\gamedata\\audio\\speech\\english\\\r\n.\\fedata\\\r\n"
    ".\\fedata\\plac\\car.viv\r\n.\\fedata\\movies\\\r\n.\\fedata\\menus\\\r\n.\\fedata\\art\\\r\n"
    ".\\fedata\\text\\\r\n.\\fedata\\text\\\r\n.\\fedata\\save\\\r\n.\\fedata\\stats\\\r\n"
    ".\\fedata\\config\\\r\n.\\fedata\\stats\\carspecs\\\r\n.\\fedata\\art\\slides\\\r\n"
    ".\\fedata\\art\\track\\\r\n.\\fedata\\art\\showcase\\\r\n.\\fedata\\movies\\\r\n";

static void write_if_missing(const char *path, const void *data, size_t n) {
    struct stat st;
    if (!stat(path, &st)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { x86_log("[nfs3] cannot write %s\n", path); return; }
    fwrite(data, 1, n, f);
    fclose(f);
    x86_log("[nfs3] wrote %s\n", path);
}

/* ---- the gamepad from the first run. Player 1's 13 controls are words at 0x6fd20c (player 2's at 0x6fd240), in this
 * order: steer right, steer left, gas, brake, handbrake, shift up, shift down, camera, horn, look behind, reset car,
 * spike strip, headlights; the timer's sampler reads them (0x48f1f0 copies them into its table). A control is
 * 04 <scan code> 00 <char> (key), 02 <button> 00 0j (button of joystick j: top nibble), or 01 <b> <a> <axis | j << 4>
 * (axis, its value v = 0..255: a < b gives (v - a) * 2 between them, or v itself when a is 0; a > b gives (a - v) * 2).
 * The game saves them in config.dat. With no config.dat, 0x4904f0 sets the defaults: the keyboard, or with a joystick
 * one of its presets (by the joystick's name, else by its type), which for our pad (DirectInput: left stick X/Y, LT Z,
 * RT Rz, buttons in HOST_PAD order) steers and accelerates with the left stick. Then player 1 gets the layout below
 * instead (the same as the other ports): gas and brake on the triggers. The game's Options > Controls changes it. */
enum { G_P1_CONTROLS = 0x6fd20c };
static const uint32_t pad_controls[13] = {
    0x0080ff01, 0x007f0001,     /* steer: left stick X (the game's own preset) */
    0x0500ff01, 0x0200ff01,     /* gas RT, brake LT (0..255) */
    0x00000002, 0x00000502, 0x00000402,   /* handbrake A, shift up RB, shift down LB */
    0x00000302, 0x00000802, 0x00000202,   /* camera Y, horn left stick press, look behind X */
    0x00000602, 0x00000902, 0x4c002604,   /* reset Back, spike strip right stick press, headlights the L key */
};

/* what each pad control does (pad_controls above and the host_pad_key calls below) */
static const HostControl controls[] = {
    { HOST_PAD_STICKS, "Steering", "Steers by degrees. The game's own Options > Controls changes the pad and the keys; it keeps them in its config.dat." },
    { HOST_PAD_RT, "Gas", "Accelerates by how far the trigger is pressed." },
    { HOST_PAD_LT, "Brake", "Brakes by how far the trigger is pressed." },
    { HOST_PAD_A, "Handbrake, accept in menus", "In menus the Enter key." },
    { HOST_PAD_RB, "Shift up", "Gear up with manual shifting." },
    { HOST_PAD_LB, "Shift down", "Gear down with manual shifting." },
    { HOST_PAD_Y, "Camera", "Changes the view." },
    { HOST_PAD_X, "Look behind", "Held: the view to the back." },
    { HOST_PAD_LSTICK, "Horn", "Sounds the horn." },
    { HOST_PAD_BACK, "Reset car", "Puts the car back on the road." },
    { HOST_PAD_RSTICK, "Spike strip", "When driving a police car." },
    { HOST_PAD_B, "Back, pause", "The Esc key: goes back in menus, pauses a race." },
    { HOST_PAD_START, "Pause, back", "The Esc key as well." },
    { HOST_PAD_UP, "Menu up", "The arrow key." },
    { HOST_PAD_DOWN, "Menu down", "The arrow key." },
    { HOST_PAD_LEFT, "Menu left", "The arrow key." },
    { HOST_PAD_RIGHT, "Menu right", "The arrow key." },
};

extern void orig_f_004904f0(X86 *c);
void f_004904f0(X86 *c) {           /* the default controls (eax 0: player 1) */
    uint32_t mode = c->r[EAX];
    orig_f_004904f0(c);
    if (mode != 0 || (M[G_P1_CONTROLS] & 0x0f) == 4) return;   /* player 1 has the keyboard: no joystick */
    memcpy(M + G_P1_CONTROLS, pad_controls, sizeof pad_controls);
    x86_log("[nfs3] default controls with a gamepad: triggers for gas and brake (Options > Controls changes them)\n");
}

extern const struct x86_fn_entry x86_functions_eacsnd[], x86_functions_voodoo2[];
extern const unsigned x86_function_count_eacsnd, x86_function_count_voodoo2;

void nfs3_render_setup(void);   /* render.c */
void nfs3_loading_setup(void);  /* loading.c: Fast loading */

void game_setup(void) {
    glide_settings = SETTINGS, glide_settings_count = sizeof SETTINGS / sizeof *SETTINGS;
    nfs3_render_setup();
    nfs3_loading_setup();
    static const char *const intro[] = { "TITLEAV.MAD", NULL }; win32_skip_intro_movies(intro);
    if (win32_load_module(EACSND_FILE, 0x10800000u, x86_functions_eacsnd, x86_function_count_eacsnd))
        x86_log("[nfs3] EACSND.DLL missing: no sound\n");
    if (win32_load_module(VOODOO2A_FILE, 0x10a00000u, x86_functions_voodoo2, x86_function_count_voodoo2))
        x86_fatal("%s missing", VOODOO2A_FILE);
    char file[1300];
    snprintf(file, sizeof file, "%s/install.win", win32_save_dir);
    write_if_missing(file, install_win, sizeof install_win - 1);
    /* what 3D Device Setup writes: the renderer DLL (EA's THRASH interface) */
    win32_reg_set_string("SOFTWARE\\Electronic Arts\\Need For Speed III", "Thrash Driver", "voodoo2a.dll");
    /* menus with the pad: A = Enter, B and Start = Esc (also the pause menu in a race), the d-pad = the arrows */
    host_pad_key(HOST_PAD_A, 0x0d);
    host_pad_key(HOST_PAD_B, 0x1b);
    host_pad_key(HOST_PAD_START, 0x1b);
    host_pad_key(HOST_PAD_UP, 0x26);
    host_pad_key(HOST_PAD_DOWN, 0x28);
    host_pad_key(HOST_PAD_LEFT, 0x25);
    host_pad_key(HOST_PAD_RIGHT, 0x27);
    host_controls(controls, (int)(sizeof controls / sizeof controls[0]));
}
