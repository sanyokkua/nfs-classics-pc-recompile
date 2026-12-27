/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * The Win32 layer for lifted Windows 9x games: what kernel32/user32/gdi32/ddraw/dsound/winmm/... the game imports,
 * implemented on macOS (host side in host). Written from the Win32/DirectX documentation; Wine's behaviour
 * notes are a reference only.
 *
 * An API function is `void name(X86 *c)`: its stdcall arguments are on the guest stack above the return address
 * (ARG(0) is the first), it returns with RET(n, value) (pops the return address and n arguments, sets eax).
 * cdecl functions (wsprintfA) use RET_CDECL. */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include "../x86/x86_rt.h"

#define ARG(n) rd32(c->r[ESP] + 4 + 4 * (n))
static inline void RET(X86 *c, int nargs, uint32_t v) { c->r[ESP] += 4 + 4 * nargs; c->r[EAX] = v; }
static inline void RET_CDECL(X86 *c, uint32_t v) { c->r[ESP] += 4; c->r[EAX] = v; }

static inline char *gstr(uint32_t a) { return a ? (char *)(M + a) : NULL; }
static inline void *gptr(uint32_t a) { return a ? (void *)(M + a) : NULL; }
uint32_t gstrdup(const char *s);                 /* a guest copy (runtime heap) */

/* imports: "dll!name" -> host function; unknown imports get a thunk that stops with the name */
typedef struct { const char *name; x86_host_fn fn; } Win32Export;
void win32_register(const Win32Export *list);
uint32_t win32_import_any_dll(const char *name);   /* "<dll>!name" of any DLL, or 0 */
int win32_import_implemented(const char *full);    /* "dll!name" is implemented */    /* each module registers its table at start */
uint32_t win32_import(const char *dllname);      /* thunk address for "dll!name" */

/* trace (PC_TRACE_API=1): every API call with its first arguments */
extern int win32_trace;
#define TRACE(fmt, ...) do { if (win32_trace) x86_log("[api] " fmt "\n", ##__VA_ARGS__); } while (0)

/* last error */
void win32_set_last_error(uint32_t e);
uint32_t win32_get_last_error(void);
void win32_set_cwd(const char *guest);
const char *win32_get_cwd(void);

/* handles: small integers 0x100 + 4k; a handle points at a host object with a type */
enum { H_FREE, H_FILE, H_FIND, H_EVENT, H_MUTEX, H_THREAD, H_PROCESS, H_WINDOW, H_STD };
typedef struct Handle { int type; void *obj; } Handle;
uint32_t handle_new(int type, void *obj);
Handle *handle_get(uint32_t h, int type);        /* NULL if not that type */
void handle_close(uint32_t h);

/* files: a guest path (C:\..., D:\..., relative) -> a host path inside the game folder; NULL if outside */
const char *win32_host_path(const char *guest, char *out, size_t n);
extern char win32_game_dir[1024];                /* the imported game folder (the "CD" and the install folder) */
extern char win32_save_dir[1024];                /* where the game's written files go (player folder) */

/* COM objects in guest memory: { vtbl, refcount, host index }. The vtable holds thunk addresses. */
typedef struct { const char *name; x86_host_fn fn; } ComMethod;
uint32_t com_vtable(const ComMethod *methods, int n);
uint32_t com_new(uint32_t vtbl, uint32_t extra_bytes, void *host);
void *com_host(uint32_t obj);                    /* the host pointer stored with com_new */
void com_AddRef(X86 *c);                         /* generic AddRef/Release (Release frees nothing) */
void com_Release(X86 *c);
#define DD_OK 0u
#define E_NOINTERFACE 0x80004002u
#define E_NOTIMPL 0x80004001u
#define DSERR_NODRIVER 0x88780078u

/* messages to the game window (user32) */
void win32_post_message(uint32_t hwnd, uint32_t msg, uint32_t wparam, uint32_t lparam);
extern uint32_t win32_main_hwnd;

/* the guest's main thread context (for callbacks from other host threads use their own context) */
extern X86 *win32_main_ctx;

/* module start-up */
/* joystick 0 as the game sees it (joyGetPosEx): axes 0..65535, buttons bit k = button k+1. A game sets its own
 * profile in game_setup(); the default maps sticks to X/Y and R/U, triggers to Z/V, pad buttons in HOST_PAD order. */
#include "../host/host.h"
typedef struct { uint32_t x, y, z, r, u, v, buttons; } Win32Joy;
extern void (*win32_joy_profile)(const HostJoy *pad, Win32Joy *out);
/* the joystick as DirectInput reports it (dinput.c): axes X Y Z Rx Ry Rz Slider0 Slider1 in 0..65535 (scaled to the
 * game's range), buttons 0/1, POV in hundredths of a degree (0xffffffff centred). A game sets its own profile. */
typedef struct { uint32_t axis[8]; uint8_t buttons[32]; uint32_t pov; } DIJoy;
extern void (*dinput_joy_profile)(const HostJoy *pad, DIJoy *out);

void win32_init_kernel32(void);
void win32_init_user32(void);
void win32_init_ddraw(void);
/* a game's own picture: called at each present of an 8-bit primary surface (pixels, pitch, palette R|G<<8|B<<16|A<<24);
 * returns 1 when it showed the frame itself (for example an upscaled one), 0 for the normal present */
extern int (*ddraw_present_hook)(const uint8_t *px, int pitch, const uint32_t palette[256]);
/* one present per game frame: between these the primary's changes are only marked; the end presents them once */
void ddraw_frame_begin(void);
void ddraw_frame_end(void);
void ddraw_frame_end_discard(void);              /* the frame is not shown (a game layer's hidden render) */
/* sleep with the guest lock dropped (other guest threads and callbacks run meanwhile); on a guest thread only */
void win32_unlocked_sleep_ns(uint64_t ns);
extern volatile int win32_woken;                 /* threads a SetEvent released that have not got the guest lock yet */
void win32_init_dsound(void);
/* a game whose sound thread fills its stream only every so often (from the write cursor on) sets this: the ms it
 * waits between fills now. The write cursor is kept that much further ahead (dsound.c). NULL: none. */
extern uint32_t (*dsound_fill_interval_ms)(void);
void win32_init_winmm(void);
void win32_init_stubs(void);
/* module.c: a game DLL lifted as a second module (file name inside the game folder, the base it was lifted for, its
 * dispatch table); 0 or -1. LoadLibraryA/GetProcAddress serve it. */
int win32_load_module(const char *file, uint32_t base, const struct x86_fn_entry *fns, unsigned nfns);
uint32_t win32_module_handle(const char *name);
void win32_module_attach(X86 *c, uint32_t base);   /* DllMain(PROCESS_ATTACH) once, at the game's LoadLibraryA */
uint32_t win32_module_proc(uint32_t base, uint32_t name);
int win32_cd_path(const char *name);             /* kernel32.c: a path in one of game_cd_dirs */
/* kernel32.c: the shared "Skip Logo Movies" row (settings.ini skip_intro, PC_SKIP_INTRO=1). The game names its
 * intro movie files (file names, any case, NULL-terminated, static); with the row On, opening one of them for reading
 * fails as a missing file, which the game takes as no movie. Call in game_setup(). */
void win32_skip_intro_movies(const char *const *names);
int win32_skip_intro(void);             /* the row's choice, for a game that skips its intro itself (with an empty list above) */
void win32_init_more(void);                      /* win9x_more.c */
/* the registry a game reads (what its installer wrote), set in game_setup(): key without the root, e.g.
 * "SOFTWARE\\<maker>\\<game>"; type 1 REG_SZ, 4 REG_DWORD */
void win32_reg_set(const char *key, const char *name, uint32_t type, const void *data, uint32_t size);
void win32_reg_set_string(const char *key, const char *name, const char *value);
void win32_init_dinput(void);                    /* dinput.c */
