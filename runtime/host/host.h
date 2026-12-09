/* SPDX-License-Identifier: GPL-3.0-or-later
 * The macOS host for the PC runtime: window, picture, input, sound. SDL3 runs on the process's main thread; the game
 * runs on its own thread. Everything here is thread-safe unless it says otherwise. The picture goes through Vulkan
 * (MoltenVK) with post effects; the kit's settings overlay (F1, Cmd+, or Back + Start) sits on top
 * (docs/settings-overlay.md in the porting kit). host.cpp lists the environment variables (test hooks).
 *
 * The player folder is ~/Library/Application Support/<title>/: player/ (the working directory of a windowed run;
 * settings.ini), save/, logs/ (game.log when not started from a terminal). */
#pragma once
#include <stdint.h>

#include "overlay_options.h"

#ifdef __cplusplus
extern "C" {
#endif

/* start the game thread (fn) and run the host loop on the main thread until the game exits */
int host_run(int (*game_main)(void *), void *arg, const char *title);
void host_quit(int code);
int host_headless(void);                         /* NFSPC_HEADLESS=1: no window, frames counted only */

/* The player folder for this title: made if missing. host_run calls it with its title; call it first to use host_dir
 * before host_run. 0, or -1 when the folder cannot be made. */
int host_init(const char *title);
/* A folder of the player's tree, no trailing slash: "root", "player", "save", "logs". NULL before host_init or for
 * another name. */
const char *host_dir(const char *which);

/* Rows of the settings overlay (overlay_options.h). Call before host_run (game_setup); the struct is copied, the strings
 * and arrays it points to must stay valid. A row whose page is a built-in one (Display, Graphics, Audio, Controls)
 * joins it; other pages come after those, Advanced is last. A keyed row is saved in settings.ini; its apply(choice,
 * at_start) runs at start (before the game starts) and on every change, on the main thread. Returns 0, or -1 after
 * host_run started. */
int host_add_option(const OverlayOption *opt);
/* Where the FPS counter goes when no bar beside or under the picture has room: fx, fy (0..1, left/top to right/bottom)
 * of the picture's 4:3 middle, a place the game's race HUD leaves free. Default 0.5, 1 (bottom centre). */
void host_set_fps_spot(float fx, float fy);
/* Extra lines for the About text (a static NULL-terminated array). Call before host_run. */
void host_set_about(const char *const *lines);

/* picture: the game's display mode (mouse coordinates, integer scale), then frames. host_present_rgba takes a frame of
 * any size (an upscaled or 16:9 picture too), pixels R | G << 8 | B << 16 | A << 24, pitch in pixels; display_aspect
 * is the picture's shape on screen (4/3, 16/9). present8 (palette entries in the same format) and present16 convert
 * a frame of the mode's size and show it at 4:3. */
void host_set_mode(int width, int height, int bpp);
void host_present_rgba(const uint32_t *pixels, int width, int height, int pitch_pixels, float display_aspect);
void host_present8(const uint8_t *pixels, int pitch, const uint32_t palette_rgba[256]);
void host_present16(const uint16_t *pixels, int pitch, int r5g6b5);
uint64_t host_frames(void);
/* a picture drawn on the GPU (runtime/host/host_vk.h, vkr_set_scene) was shown: counted like a presented frame */
void host_count_frame(void);

/* keyboard: Win32 virtual-key codes; the host posts WM_KEYDOWN/UP to the game and keeps the state. While the settings
 * overlay is open the game gets no key downs, mouse events or pad input (a neutral pad); key ups still arrive. */
int host_key_down(int vk);
typedef void (*host_key_fn)(int vk, int scancode, int down);
void host_on_key(host_key_fn fn);

/* mouse in picture pixels (the game's display mode); button 0 left, 1 right; move events have button -1 */
typedef void (*host_mouse_fn)(int x, int y, int button, int down);
void host_on_mouse(host_mouse_fn fn);

/* gamepad 0 (the first one), raw but cleaned: sticks 0..65535 with exactly 32768 at rest (radial dead zone), triggers
 * 0..65535 (0 at rest). How it becomes the game's joystick is the game's profile (runtime/win32/winmm.c). */
enum { HOST_PAD_A, HOST_PAD_B, HOST_PAD_X, HOST_PAD_Y, HOST_PAD_LB, HOST_PAD_RB, HOST_PAD_BACK, HOST_PAD_START,
       HOST_PAD_LSTICK, HOST_PAD_RSTICK, HOST_PAD_UP, HOST_PAD_DOWN, HOST_PAD_LEFT, HOST_PAD_RIGHT, HOST_PAD_COUNT };
typedef struct { uint32_t lx, ly, rx, ry, lt, rt; uint32_t buttons; int present; } HostJoy;
void host_joystick(int index, HostJoy *out);
/* a pad button that also presses a key (Win32 virtual key, 0 = none): menus that only read the keyboard */
void host_pad_key(int button, int vk);
/* menus worked with the mouse (Porsche Unleashed): while active() returns non-zero the pad moves the game's mouse pointer
 * (left stick, d-pad) and A clicks (left button) */
void host_pad_pointer(int (*active)(void));
/* the Controls page's mapping rows ({label, keys, help} each; strings kept by the caller): they replace the built-in
 * pad rows (NFS SE's); Full Screen and Settings stay. Call before the overlay starts (game_setup). */
void host_controls_info(const char *const (*rows)[3], int n);
void host_rumble(int index, float low, float high, int ms);

/* sound: a mixer callback the host calls from its audio thread with 44.1 kHz stereo s16 frames to fill */
typedef void (*host_mix_fn)(int16_t *out, int frames, void *user);
void host_audio_start(host_mix_fn fn, void *user);
/* frames (44.1 kHz) the mixer is asked for at once: the device period (441 headless, 0 before the start) */
int host_audio_period(void);

/* NFSPC_LATENCY_PROBE=<hex address> (test): the time of the last key down, for the Glide layer to time the picture that answers
 * it (0: none waiting) */
extern volatile uint64_t host_probe_key_ns;

/* time */
uint64_t host_ticks_ns(void);
void host_sleep_ns(uint64_t ns);
/* test scripts: the game's race clock in seconds (called by the game thread); applies the R<seconds> steps of
 * NFSPC_KEYS / NFSPC_PAD that are due */
void host_test_race_time(double t);

#ifdef __cplusplus
}
#endif
