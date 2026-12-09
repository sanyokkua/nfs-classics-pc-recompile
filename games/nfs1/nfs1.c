/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS SE (Windows) set-up done by the original installer (INFSW.EXE): gamedata\config\paths.dat, a table of 19 path
 * strings of 80 bytes each that the retail build requires (it exits without it). The movie path must name the CD
 * drive: the game checks GetDriveTypeA on its drive letter and that title.tgv exists there. The runtime maps every
 * drive letter to the game folder and reports D: as a CD, so the movies "on D:" are read from the game folder.
 * Entry order and the relative paths are the game's own built-in development defaults (code at 0x42a1f0).
 *
 * nfs.cfg (install folder): four words the installer writes, read at start (0x432144): YESSOUND|NOSOUND,
 * VIDEO|NOVIDEO|LOWVIDEO (FMV), ENGLISH|GERMAN, REMOTE|NOREMOTE. Without it the game runs silent.
 *
 * Gamepad. The game reads joystick 0 through winmm (wrapper 0x48d040/0x48d0b0/0x48d1d0) and keeps it only when
 * gamedata\config\joystick.cfg holds a calibration (92 bytes, copied to 0x4fce88; missing or wrong size = the
 * calibration screen at boot; at rest X/Y must be within 75 of the stored centres). With Z and R present it runs
 * "pedal mode": Z is gas and R is brake, each 65535 at rest and 0 fully pressed; X steers. Buttons 1-4 are read:
 * in menus 1 = Space and 2 = Enter, and stick/d-pad moves the selection; in the race they are shift up/down (when the
 * shifter is "joystick buttons"), view and the fourth key. Which device steers, accelerates and shifts is three
 * words of config.dat (offsets 0x5f36/0x5f38/0x5f3a: 0 keyboard, 1 analog joystick, 3 joystick buttons). */
#include "../../runtime/win32/win32.h"
#include <dispatch/dispatch.h>
#include <pthread.h>

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* on the CD, read-only (kernel32.c, game_cd_dirs): the race start's By_R&T trap must fail as on the disc */
const char *const game_cd_dirs[] = { "simdata", NULL };

static const char *const paths[19] = {
    "gamedata\\config\\", "gamedata\\savegame\\", "frontend\\speech\\", "simdata\\soundbnk\\", "frontend\\music\\",
    "frontend\\art\\", "gamedata\\modem\\", "D:\\frontend\\movie\\", "gamedata\\replay\\", "simdata\\misc\\",
    "simdata\\etrackfm\\", "simdata\\ntrackfm\\", "simdata\\slides\\", "simdata\\carfams\\", "simdata\\soundbnk\\",
    "simdata\\carspecs\\", "simdata\\dash\\", "simdata\\misc\\", "frontend\\show\\",
};

static void write_if_missing(const char *path, const void *data, size_t n) {
    struct stat st;
    if (!stat(path, &st)) return;
    FILE *f = fopen(path, "wb");
    if (!f) { x86_log("[nfs1] cannot write %s\n", path); return; }
    fwrite(data, 1, n, f);
    fclose(f);
    x86_log("[nfs1] wrote %s\n", path);
}

/* the calibration the game's own screen (0x43bc00) stores for an axis range 0..65535 centred at 32768:
 * scales are 16.16 n/(range+1), ranges above 0x7ffa clamped as the game does */
static int32_t jscale(int32_t num, int32_t range, int clamp) {
    if (clamp && range > 0x7ffa) range = 0x7ffa;
    return range <= 1 ? range : (int32_t)(((int64_t)num << 16) / (range + 1));
}
static void write_joystick_cfg(const char *path) {
    const int32_t lo = 0, c = 32768, hi = 65535;
    int32_t v[23] = {
        lo, c, hi, jscale(35, c - lo, 1), jscale(35, hi - c, 1), lo + (c - lo) / 2, c + (hi - c) / 2,     /* X */
        lo, c, hi, jscale(35, c - lo, 1), jscale(35, hi - c, 1), lo + (c - lo) / 2, c + (hi - c) / 2,     /* Y */
        lo, c, hi, jscale(35, c - lo, 1), jscale(38, hi - c, 0), jscale(36, (hi - lo) / 2 - 1, 0),          /* Z */
        lo, hi, jscale(36, (hi - lo) / 2 - 1, 0),                                                           /* R */
    };
    write_if_missing(path, v, sizeof v);
}

/* once per player folder: the pad drives steering (analog), gas/brake (analog pedals) and shifting (buttons). The game
 * itself falls back to the keyboard when no pad is found at boot, and the player can change it in Options. */
static void select_pad_in_config(const char *cfgdir) {
    char mark[1300], dst[1300], src[1300];
    struct stat st;
    snprintf(mark, sizeof mark, "%s/.pad-defaults", cfgdir);
    if (!stat(mark, &st)) return;
    snprintf(dst, sizeof dst, "%s/config.dat", cfgdir);
    uint8_t *d = NULL;
    size_t n = 0;
    const char *from = !stat(dst, &st) ? dst : win32_host_path("gamedata\\config\\config.dat", src, sizeof src);
    FILE *f = fopen(from, "rb");
    if (f) {
        d = malloc(24402);
        n = fread(d, 1, 24402, f);
        fclose(f);
    }
    if (n != 24402) { x86_log("[nfs1] config.dat not found or wrong size; pad defaults skipped\n"); free(d); return; }
    d[0x5f36] = 1; d[0x5f37] = 0;                 /* steering: analog joystick */
    d[0x5f38] = 1; d[0x5f39] = 0;                 /* gas/brake: analog */
    d[0x5f3a] = 3; d[0x5f3b] = 0;                 /* shifting: joystick buttons */
    f = fopen(dst, "wb");
    if (f) { fwrite(d, 1, n, f); fclose(f); x86_log("[nfs1] config.dat: gamepad selected for the controls\n"); }
    free(d);
    f = fopen(mark, "wb");
    if (f) fclose(f);
}

/* pad -> the game's joystick: left stick = X/Y, RT = gas (Z), LT = brake (R), RB/LB = buttons 1/2
 * (shift up/down; Space/Enter in menus), Y = button 3, X = button 4. Keys: A = Enter, B and Start = Esc, d-pad =
 * arrows (the game's joystick menu path moves left/right only on some screens). */
static void nfs1_pad(const HostJoy *p, Win32Joy *o) {
    o->x = p->lx; o->y = p->ly;
    o->z = 65535 - p->rt;
    o->r = 65535 - p->lt;
    o->u = p->rx; o->v = p->ry;
    uint32_t b = p->buttons;
    o->buttons = (b >> HOST_PAD_RB & 1) | (b >> HOST_PAD_LB & 1) << 1 | (b >> HOST_PAD_Y & 1) << 2 | (b >> HOST_PAD_X & 1) << 3;
}

/* Enter and Esc reach the game as short taps. A menu acts on the key down and the next screen reads which keys are
 * held when it opens: on 1996 PCs it took longer to load than a key press lasts, here it opens within a few ms, so an
 * ordinary press (100 ms, keyboard or pad A/B/Start) went through the name box and opened Car Showcase in Control
 * Central. The key up is sent TAP_MS after the down (or at the real key up, if that comes first); 20-60 ms taps were
 * tested to work and stay on their screen, 100 ms went through. Other keys (driving, arrows) keep their real length. */
enum { TAP_MS = 30 };
static pthread_mutex_t tap_mu = PTHREAD_MUTEX_INITIALIZER;
static struct { int held, sc; unsigned gen; } tap[2];
static void post_key(int vk, int sc, int down) {
    if (!win32_main_hwnd) return;
    int sys = vk == 0x12;               /* Alt (as user32.c posts keys) */
    win32_post_message(win32_main_hwnd, down ? (sys ? 0x104 : 0x100) : (sys ? 0x105 : 0x101), (uint32_t)vk,
                       1u | (uint32_t)(sc & 0xff) << 16 | (down ? 0 : 0xc0000000u));
}
static void tap_up(void *ctx) {
    uintptr_t v = (uintptr_t)ctx;
    int i = (int)(v & 1);
    pthread_mutex_lock(&tap_mu);
    if (tap[i].held && tap[i].gen == (unsigned)(v >> 1)) {
        tap[i].held = 0;
        post_key(i ? 0x1b : 0x0d, tap[i].sc, 0);
    }
    pthread_mutex_unlock(&tap_mu);
}
static void nfs1_key(int vk, int sc, int down) {
    if (vk != 0x0d && vk != 0x1b) { post_key(vk, sc, down); return; }
    int i = vk == 0x1b;
    pthread_mutex_lock(&tap_mu);
    if (down && !tap[i].held) {
        tap[i].held = 1;
        tap[i].sc = sc;
        tap[i].gen++;
        post_key(vk, sc, 1);
        dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, TAP_MS * 1000000ll),
                         dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0),
                         (void *)(uintptr_t)((uintptr_t)tap[i].gen << 1 | (uintptr_t)i), tap_up);
    } else if (!down && tap[i].held) {
        tap[i].held = 0;
        post_key(vk, sc, 0);
    }
    pthread_mutex_unlock(&tap_mu);
}

void nfs1_render_setup(void);    /* render.c: upscaled and 16:9 race picture */
void nfs1_distance_setup(void);  /* distance.c: the View distance row */
void nfs1_fps60_setup(void);     /* fps60.c: 60 / 120 fps races */

void game_setup(void) {
    nfs1_render_setup();
    host_set_fps_spot(0.0f, 0.09f);    /* the FPS counter under the top bar, left (the cockpit fills the bottom) */
    nfs1_distance_setup();
    nfs1_fps60_setup();
    win32_joy_profile = nfs1_pad;
    if (!getenv("NFSPC_NO_TAP")) host_on_key(nfs1_key);   /* after user32 set its own (win32_init_user32) */
    host_pad_key(HOST_PAD_A, 0x0d);
    host_pad_key(HOST_PAD_B, 0x1b);
    host_pad_key(HOST_PAD_START, 0x1b);
    host_pad_key(HOST_PAD_UP, 0x26);
    host_pad_key(HOST_PAD_DOWN, 0x28);
    host_pad_key(HOST_PAD_LEFT, 0x25);
    host_pad_key(HOST_PAD_RIGHT, 0x27);
    char dir[1200], file[1300];
    static const char cfg[] = "YESSOUND VIDEO ENGLISH NOREMOTE ";
    snprintf(file, sizeof file, "%s/nfs.cfg", win32_save_dir);
    write_if_missing(file, cfg, sizeof cfg - 1);
    snprintf(dir, sizeof dir, "%s/gamedata", win32_save_dir);
    mkdir(dir, 0755);
    snprintf(dir, sizeof dir, "%s/gamedata/config", win32_save_dir);
    mkdir(dir, 0755);
    snprintf(file, sizeof file, "%s/paths.dat", dir);
    char table[19 * 80];
    memset(table, 0, sizeof table);
    for (int k = 0; k < 19; k++) snprintf(table + 80 * k, 80, "%s", paths[k]);
    write_if_missing(file, table, sizeof table);
    snprintf(file, sizeof file, "%s/joystick.cfg", dir);
    write_joystick_cfg(file);
    select_pad_in_config(dir);
}
