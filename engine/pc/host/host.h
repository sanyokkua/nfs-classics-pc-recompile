/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * The Mac host of the PC runtime: window, picture (Metal), input, sound, settings. SDL3 runs on the process's main
 * thread, the game on a thread of its own. Everything here is thread-safe unless it says otherwise. The settings
 * overlay (F1, Cmd+, or Back + Start) is the kit's. window.mm lists the test variables.
 *
 * The player folder is ~/Library/Application Support/<title>/: player/ (the working directory of a windowed run;
 * settings.ini, controls.ini), save/, logs/ (game.log when not started from a terminal). */
#pragma once
#include <stdint.h>

#include "overlay_options.h"

#ifdef __cplusplus
extern "C" {
#endif

/* start the game thread (fn) and run the host loop on the main thread until the game exits */
int host_run(int (*game_main)(void *), void *arg, const char *title);
void host_quit(int code);
int host_headless(void);                         /* PC_HEADLESS=1: no window, frames counted only */

/* The player folder for this title: made if missing. host_run calls it with its title; call it first to use host_dir
 * before host_run. 0, or -1 when the folder cannot be made. */
int host_init(const char *title);
/* A folder of the player's tree, no trailing slash: "root", "player", "save", "logs". NULL before host_init or for
 * another name. */
const char *host_dir(const char *which);

/* The game's own rows of the settings overlay (overlay_options.h), from game_setup. The struct is copied, what it points
 * to must stay. Its rows stand before the host's picture effects in Graphics, else after the host's of that section.
 * 0, or -1 after host_run started. */
int host_add_row(const OverlayRow *row);

/* picture: the game's display mode (mouse coordinates, integer scale), then frames. host_present_rgba takes a frame of
 * any size (an upscaled or 16:9 picture too), pixels R | G << 8 | B << 16 | A << 24, pitch in pixels; display_aspect
 * is the picture's shape on screen (4/3, 16/9). present8 (palette entries in the same format) and present16 convert
 * a frame of the mode's size and show it at 4:3. */
void host_set_mode(int width, int height, int bpp);
void host_present_rgba(const uint32_t *pixels, int width, int height, int pitch_pixels, float display_aspect);
void host_present8(const uint8_t *pixels, int pitch, const uint32_t palette_rgba[256]);
void host_present16(const uint16_t *pixels, int pitch, int r5g6b5);
uint64_t host_frames(void);
void host_count_frame(void);                     /* a picture drawn on the GPU (picture.h) was shown: counts like a frame */

/* keyboard: Win32 virtual-key codes; the host posts WM_KEYDOWN/UP to the game and keeps the state. While the settings
 * overlay is open the game gets no key downs, mouse events or pad input (a neutral pad); key ups still arrive. */
int host_key_down(int vk);
typedef void (*host_key_fn)(int vk, int scancode, int down);
void host_on_key(host_key_fn fn);

/* mouse in picture pixels (the game's display mode); button 0 left, 1 right; move events have button -1 */
typedef void (*host_mouse_fn)(int x, int y, int button, int down);
void host_on_mouse(host_mouse_fn fn);

/* gamepad 0 (the first one) and 1 (host_pad_ports), raw but cleaned: sticks 0..65535 with exactly 32768 at rest (radial dead zone), triggers
 * 0..65535 (0 at rest). How it becomes the game's joystick is the game's profile (win32/winmm.c). */
enum { HOST_PAD_A, HOST_PAD_B, HOST_PAD_X, HOST_PAD_Y, HOST_PAD_LB, HOST_PAD_RB, HOST_PAD_BACK, HOST_PAD_START,
       HOST_PAD_LSTICK, HOST_PAD_RSTICK, HOST_PAD_UP, HOST_PAD_DOWN, HOST_PAD_LEFT, HOST_PAD_RIGHT, HOST_PAD_COUNT,
       HOST_PAD_LT = HOST_PAD_COUNT, HOST_PAD_RT, HOST_PAD_SLOTS, HOST_PAD_STICKS = HOST_PAD_SLOTS };
typedef struct { uint32_t lx, ly, rx, ry, lt, rt; uint32_t buttons; int present; } HostJoy;
void host_joystick(int index, HostJoy *out);
/* How many controllers the game may have: 1 (default) or 2, from game_setup. The second one has the player's layout too, but no keys and
 * no pointer. A controller keeps its place when the other one goes away. */
void host_pad_ports(int n);
/* a pad button that also presses a key (Win32 virtual key, 0 = none): menus that only read the keyboard */
void host_pad_key(int button, int vk);
/* menus worked with the mouse: while active() returns non-zero the pad moves the game's mouse pointer
 * (left stick, d-pad) and A clicks (left button) */
void host_pad_pointer(int (*active)(void));
/* What each pad control does in this game, for the Controls section: a HOST_PAD_* value (HOST_PAD_STICKS: the stick that
 * steers), the function in a few words, one sentence more. Each gets a row to move it. The array must stay. From
 * game_setup. */
typedef struct { int control; const char *function, *help; } HostControl;
void host_controls(const HostControl *list, int n);
void host_rumble(int index, float low, float high, int ms);

/* sound: a mixer callback the host calls from its audio thread with 44.1 kHz stereo s16 frames to fill */
typedef void (*host_mix_fn)(int16_t *out, int frames, void *user);
void host_audio_start(host_mix_fn fn, void *user);
/* frames (44.1 kHz) the mixer is asked for at once: the device period (441 headless, 0 before the start) */
int host_audio_period(void);

/* PC_LATENCY_PROBE=<hex address> (test): the time of the last key down, for the Glide layer to time the picture that answers
 * it (0: none waiting) */
extern volatile uint64_t host_probe_key_ns;

/* time */
uint64_t host_ticks_ns(void);
void host_sleep_ns(uint64_t ns);
/* test scripts: the game's race clock in seconds (called by the game thread); applies the R<seconds> steps of
 * PC_KEYS / PC_PAD that are due */
void host_test_race_time(double t);

#ifdef __cplusplus
}
#endif
