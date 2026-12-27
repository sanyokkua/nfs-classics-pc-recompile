/* SPDX-License-Identifier: MIT
 * Need for Speed Porsche Unleashed (PC, 2000): Porsche.exe of EA's patch 3.5 with the 3Dfx renderer Drivers\voodoo2z.dll
 * (EA's THRASH interface over Glide 3), lifted as a module. */
#include "win32/win32.h"
#include "host/host.h"
#include "glide/glide.h"
#include "glide_settings.h"
#include "game.h"
#include "addr.h"

#include <string.h>

const char game_title[] = "Need for Speed Porsche Unleashed (PC)", game_folder[] = "NFS";
const char game_exe[] = "Porsche.exe";
const char game_volume_label[] = "NFS5";

extern const struct x86_fn_entry x86_functions_voodoo2[];
extern const unsigned x86_function_count_voodoo2;


/* ---- the gamepad. The game's Options > Controllers > default controller "Gamepad" binds: accelerate / brake joystick
 * Y up / down, steer X, handbrake button 1, look behind 3, reset car 4, cameras 6, shift up 8, shift down 9 (seen in
 * its Controllers page, 2026-12-09). The pad is shown to the game so that those defaults are a modern layout: Y is the
 * triggers (RT up = accelerate, LT down = brake), X the left stick, the buttons A, -, X, Back, -, Y, -, RB, LB. A player
 * starts on the keyboard; only Gamepad there and then "reset defaults" puts the joystick on the controls (the game keeps
 * them in the player's save). The port does that once per player when a pad is there (padsetup.c). */
static void pad_profile(const HostJoy *p, DIJoy *o) {
    o->axis[0] = p->lx;
    int32_t y = 32768 + ((int32_t)p->lt - (int32_t)p->rt) / 2;
    o->axis[1] = (uint32_t)(y < 0 ? 0 : y > 65535 ? 65535 : y);
    o->axis[3] = p->rx;
    o->axis[4] = p->ry;
    static const int map[10] = { HOST_PAD_A, HOST_PAD_B, HOST_PAD_X, HOST_PAD_BACK, HOST_PAD_LSTICK, HOST_PAD_Y,
                                 HOST_PAD_RSTICK, HOST_PAD_RB, HOST_PAD_LB, HOST_PAD_START };
    for (int k = 0; k < 10; k++) o->buttons[k] = p->buttons >> map[k] & 1;
    uint32_t b = p->buttons;
    int u = b >> HOST_PAD_UP & 1, d = b >> HOST_PAD_DOWN & 1, l = b >> HOST_PAD_LEFT & 1, r = b >> HOST_PAD_RIGHT & 1;
    o->pov = u && r ? 4500 : r && d ? 13500 : d && l ? 22500 : l && u ? 31500 : u ? 0 : r ? 9000 : d ? 18000 : l ? 27000 : 0xffffffffu;
}

static const HostControl controls[] = {
    { HOST_PAD_STICKS, "Steering, menu pointer", "Steers by degrees. In menus and in the pause menu it moves the pointer, as the mouse does." },
    { HOST_PAD_RT, "Accelerate", "By how far the trigger is pressed." },
    { HOST_PAD_LT, "Brake", "By how far the trigger is pressed." },
    { HOST_PAD_A, "Handbrake, click in menus", "In menus it clicks where the pointer is." },
    { HOST_PAD_RB, "Shift up", "Gear up with manual shifting." },
    { HOST_PAD_LB, "Shift down", "Gear down with manual shifting." },
    { HOST_PAD_Y, "Change camera", "The next camera of the race." },
    { HOST_PAD_X, "Look behind", "Shows the road behind while it is held." },
    { HOST_PAD_BACK, "Reset car", "Puts the car back on the road." },
    { HOST_PAD_B, "Pause, back", "The Esc key." },
    { HOST_PAD_START, "Pause, back", "The Esc key as well. The first time a controller is connected, a player whose controls are on the keyboard gets "
                                    "these controls once; the game's own Options > Controllers changes any of them." },
};

/* the sound thread (0x58f880) sleeps this many ms between fills of its stream (8 at 32 kHz, 50 at 16 kHz while a menu
 * movie plays) and fills from the write cursor to 5 ms past it (0x58f8f0) */
static uint32_t sound_fill_interval_ms(void) { return M[0x6b48e1]; }

/* the menus are worked with the mouse: the pad moves the pointer and A clicks, outside a race and while a race stands
 * still (its step counter unchanged for 250 ms: the pause menu, the results), not while it runs */
extern int nfs5_in_race;                 /* simtest.c */
static int menus_shown(void) {
    static uint32_t last_step;
    static uint64_t since;
    if (!nfs5_in_race) return 1;
    uint32_t step = rd32(D_STEP);
    uint64_t now = host_ticks_ns();
    if (step != last_step || !since) { last_step = step; since = now; return 0; }
    return now - since > 250000000ull;
}

void nfs5_render_setup(void);   /* render.c */

void game_setup(void) {
    glide_settings = SETTINGS, glide_settings_count = sizeof SETTINGS / sizeof *SETTINGS;
    glide_texture_memory = 16u << 20;    /* the highest details need more than 4 MB: the game loaded thousands of textures a second again */
    nfs5_render_setup();
    dinput_joy_profile = pad_profile;
    dsound_fill_interval_ms = sound_fill_interval_ms;
    host_pad_pointer(menus_shown);
    host_controls(controls, (int)(sizeof controls / sizeof controls[0]));
    host_pad_key(HOST_PAD_B, 0x1b);
    host_pad_key(HOST_PAD_START, 0x1b);
    static const char *const intro[] = { "earts-av.mad", "inPC-av.mad", NULL }; win32_skip_intro_movies(intro);
    /* the renderer of an installed game (game.json "modules") */
    if (win32_load_module("Drivers\\voodoo2z.dll", 0x10a00000u, x86_functions_voodoo2, x86_function_count_voodoo2))
        x86_fatal("Drivers\\voodoo2z.dll missing");
    static const char key[] = "SOFTWARE\\Electronic Arts\\Need for Speed - Porsche Unleashed";
    win32_reg_set_string(key, "Thrash Driver", "voodoo2");
    win32_reg_set_string(key, "Install Dir", "C:\\NFS");
    win32_reg_set_string(key, "CD Drive", "D:\\");
}
