/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * user32.dll and gdi32.dll for a full-screen DirectDraw game: one window, its message queue (keyboard from the host),
 * the game's window procedure, a few metrics. The picture itself goes through ddraw.c. */
#include "win32.h"
#include "../host/host.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

enum { WM_CREATE = 0x01, WM_DESTROY = 0x02, WM_ACTIVATE = 0x06, WM_SETFOCUS = 0x07, WM_PAINT = 0x0f,
       WM_CLOSE = 0x10, WM_QUIT = 0x12, WM_ACTIVATEAPP = 0x1c, WM_KEYDOWN = 0x100, WM_KEYUP = 0x101, WM_CHAR = 0x102,
       WM_SYSKEYDOWN = 0x104, WM_SYSKEYUP = 0x105 };

uint32_t win32_main_hwnd;
static uint32_t wndproc, class_name;
static int width = 640, height = 480;

/* ---- the message queue (one: the game window's thread) */
typedef struct { uint32_t hwnd, msg, wparam, lparam, time; } Msg;
#define QSIZE 1024
static Msg q[QSIZE];
static unsigned qhead, qtail;
static pthread_mutex_t qm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t qcv = PTHREAD_COND_INITIALIZER;

void win32_post_message(uint32_t hwnd, uint32_t msg, uint32_t wparam, uint32_t lparam) {
    pthread_mutex_lock(&qm);
    if (qtail - qhead < QSIZE) {
        q[qtail++ % QSIZE] = (Msg){ hwnd, msg, wparam, lparam, (uint32_t)(host_ticks_ns() / 1000000ull) };
        pthread_cond_broadcast(&qcv);
    }
    pthread_mutex_unlock(&qm);
}

/* keyboard from the host: WM_KEYDOWN/UP with the scan code in lparam bits 16-23, repeat count 1 */
static void on_key(int vk, int sc, int down) {
    if (!win32_main_hwnd) return;
    uint32_t lp = 1u | (uint32_t)(sc & 0xff) << 16 | (down ? 0 : 0xc0000000u);
    int sys = vk == 0x12;               /* Alt */
    win32_post_message(win32_main_hwnd, down ? (sys ? WM_SYSKEYDOWN : WM_KEYDOWN) : (sys ? WM_SYSKEYUP : WM_KEYUP),
                       (uint32_t)vk, lp);
}

/* mouse: the cursor position in client (= picture) pixels, buttons as MK_ flags */
enum { WM_MOUSEMOVE = 0x200, WM_LBUTTONDOWN = 0x201, WM_LBUTTONUP = 0x202, WM_RBUTTONDOWN = 0x204,
       WM_RBUTTONUP = 0x205, MK_LBUTTON = 1, MK_RBUTTON = 2 };
static int cur_x = 320, cur_y = 240;
static uint32_t mk;

void win32_cursor(int *x, int *y, uint32_t *buttons) { *x = cur_x; *y = cur_y; *buttons = mk; }

static void on_mouse(int x, int y, int button, int down) {
    if (!win32_main_hwnd) return;
    cur_x = x;
    cur_y = y;
    uint32_t lp = (uint32_t)(y & 0xffff) << 16 | (uint32_t)(x & 0xffff), msg = WM_MOUSEMOVE;
    if (button == 0) { msg = down ? WM_LBUTTONDOWN : WM_LBUTTONUP; mk = down ? mk | MK_LBUTTON : mk & ~MK_LBUTTON; }
    if (button == 1) { msg = down ? WM_RBUTTONDOWN : WM_RBUTTONUP; mk = down ? mk | MK_RBUTTON : mk & ~MK_RBUTTON; }
    win32_post_message(win32_main_hwnd, msg, mk, lp);
}

static uint32_t call_wndproc(X86 *c, uint32_t hwnd, uint32_t msg, uint32_t wp, uint32_t lp) {
    if (!wndproc) return 0;
    uint32_t a[4] = { hwnd, msg, wp, lp };
    TRACE("WndProc msg %x wp %x lp %x", msg, wp, lp);
    return x86_callback(c, wndproc, 4, a);
}

static void RegisterClassA(X86 *c) {
    uint32_t wc = ARG(0);
    wndproc = rd32(wc + 4);
    class_name = rd32(wc + 36);
    TRACE("RegisterClassA proc %08x class \"%s\"", wndproc, class_name > 0xffff ? gstr(class_name) : "#atom");
    RET(c, 1, 0xc001);
}

/* a shown window becomes the active application: once, at ShowWindow or at CreateWindowExA with WS_VISIBLE (one game
 * never calls ShowWindow; without WM_ACTIVATEAPP its menus ignored the keyboard) */
static void activate_once(uint32_t hwnd) {
    static int shown;
    if (!shown) {
        shown = 1;
        win32_post_message(hwnd, WM_ACTIVATEAPP, 1, 0);
        win32_post_message(hwnd, WM_ACTIVATE, 1, 0);
        win32_post_message(hwnd, WM_SETFOCUS, 0, 0);
    }
}
static void CreateWindowExA(X86 *c) {
    win32_main_hwnd = 0x00010010;
    TRACE("CreateWindowExA \"%s\" style %08x %ux%u", ARG(2) ? gstr(ARG(2)) : "", ARG(3), ARG(6), ARG(7));
    uint32_t cs = x86_alloc(48, 16);       /* CREATESTRUCTA */
    wr32(cs + 0, ARG(11));
    wr32(cs + 20, ARG(7));
    wr32(cs + 24, ARG(6));
    wr32(cs + 36, ARG(3));
    wr32(cs + 44, ARG(0));
    uint32_t hwnd = win32_main_hwnd;
    RET(c, 12, hwnd);
    uint32_t eax = hwnd;
    call_wndproc(c, hwnd, WM_CREATE, 0, cs);
    if (rd32(cs + 36) & 0x10000000u) activate_once(hwnd);   /* WS_VISIBLE */
    c->r[EAX] = eax;
}

static void ShowWindow(X86 *c) {
    uint32_t hwnd = ARG(0);
    RET(c, 2, 0);
    activate_once(hwnd);
}

static int get_message(uint32_t pmsg, int wait) {
    x86_unlock();
    pthread_mutex_lock(&qm);
    while (qhead == qtail && wait) {
        struct timespec dl;
        clock_gettime(CLOCK_REALTIME, &dl);
        dl.tv_nsec += 50 * 1000000;
        if (dl.tv_nsec >= 1000000000) { dl.tv_sec++; dl.tv_nsec -= 1000000000; }
        pthread_cond_timedwait(&qcv, &qm, &dl);
    }
    int got = qhead != qtail;
    Msg m = got ? q[qhead++ % QSIZE] : (Msg){ 0 };
    pthread_mutex_unlock(&qm);
    x86_lock();
    if (got) {
        wr32(pmsg + 0, m.hwnd);
        wr32(pmsg + 4, m.msg);
        wr32(pmsg + 8, m.wparam);
        wr32(pmsg + 12, m.lparam);
        wr32(pmsg + 16, m.time);
        wr32(pmsg + 20, 0);
        wr32(pmsg + 24, 0);
    }
    return got;
}

static void GetMessageA(X86 *c) {
    uint32_t pmsg = ARG(0);
    get_message(pmsg, 1);
    RET(c, 4, rd32(pmsg + 4) != WM_QUIT);
}

static void PeekMessageA(X86 *c) {
    uint32_t pmsg = ARG(0), remove = ARG(4);
    pthread_mutex_lock(&qm);
    int any = qhead != qtail;
    if (any && !(remove & 1)) {
        Msg m = q[qhead % QSIZE];
        wr32(pmsg + 0, m.hwnd); wr32(pmsg + 4, m.msg); wr32(pmsg + 8, m.wparam); wr32(pmsg + 12, m.lparam);
    }
    pthread_mutex_unlock(&qm);
    if (any && (remove & 1)) get_message(pmsg, 0);
    RET(c, 5, any);
}

static void DispatchMessageA(X86 *c) {
    uint32_t pmsg = ARG(0);
    uint32_t hwnd = rd32(pmsg), msg = rd32(pmsg + 4), wp = rd32(pmsg + 8), lp = rd32(pmsg + 12);
    RET(c, 1, 0);
    c->r[EAX] = call_wndproc(c, hwnd, msg, wp, lp);
}

static void TranslateMessage(X86 *c) {
    uint32_t pmsg = ARG(0);
    uint32_t msg = rd32(pmsg + 4), vk = rd32(pmsg + 8);
    if (msg == WM_KEYDOWN) {
        uint32_t ch = 0;
        if ((vk >= '0' && vk <= '9') || vk == ' ' || vk == 0x0d || vk == 0x08 || vk == 0x1b) ch = vk;
        else if (vk >= 'A' && vk <= 'Z') ch = host_key_down(0x10) ? vk : vk + 32;
        if (ch) win32_post_message(rd32(pmsg), WM_CHAR, ch, rd32(pmsg + 12));
    }
    RET(c, 1, msg == WM_KEYDOWN);
}

static void DefWindowProcA(X86 *c) {
    uint32_t msg = ARG(1);
    if (msg == WM_CLOSE) win32_post_message(ARG(0), WM_DESTROY, 0, 0);
    RET(c, 4, 0);
}

static void PostMessageA(X86 *c) { win32_post_message(ARG(0), ARG(1), ARG(2), ARG(3)); RET(c, 4, 1); }
static void PostQuitMessage(X86 *c) { win32_post_message(win32_main_hwnd, WM_QUIT, ARG(0), 0); RET(c, 1, 0); }
static void DestroyWindow(X86 *c) {
    uint32_t hwnd = ARG(0);
    RET(c, 1, 1);
    call_wndproc(c, hwnd, WM_DESTROY, 0, 0);
    c->r[EAX] = 1;
}

static void GetKeyState(X86 *c) {
    uint32_t vk = ARG(0);
    RET(c, 1, host_key_down((int)vk) ? 0xffff8000u : 0);
}
static void GetAsyncKeyState(X86 *c) { RET(c, 1, host_key_down((int)ARG(0)) ? 0xffff8000u : 0); }

static void GetSystemMetrics(X86 *c) {
    uint32_t i = ARG(0);
    RET(c, 1, i == 0 ? (uint32_t)width : i == 1 ? (uint32_t)height : 0);
}

static void GetClientRect(X86 *c) {
    uint32_t r = ARG(1);
    wr32(r, 0); wr32(r + 4, 0); wr32(r + 8, (uint32_t)width); wr32(r + 12, (uint32_t)height);
    RET(c, 2, 1);
}

static void BeginPaint(X86 *c) { memset(M + ARG(1), 0, 64); wr32(ARG(1), 0x2000); RET(c, 2, 0x2000); }
static void MessageBoxA(X86 *c) {
    x86_log("[user32] MessageBox \"%s\": %s\n", ARG(2) ? gstr(ARG(2)) : "", ARG(1) ? gstr(ARG(1)) : "");
    RET(c, 4, 1);
}

static void ok1(X86 *c) { RET(c, 1, 1); }
static void ok2(X86 *c) { RET(c, 2, 1); }
static void ok3(X86 *c) { RET(c, 3, 1); }
static void ok4(X86 *c) { RET(c, 4, 1); }
static void ok7(X86 *c) { RET(c, 7, 1); }
static void zero1(X86 *c) { RET(c, 1, 0); }
static void zero2(X86 *c) { RET(c, 2, 0); }
static void zero4(X86 *c) { RET(c, 4, 0); }
static void GetDesktopWindow(X86 *c) { RET(c, 0, 0x00010001); }
static void GetActiveWindow(X86 *c) { RET(c, 0, win32_main_hwnd); }
static void LoadCursorA(X86 *c) { RET(c, 2, 0x3001); }
static void LoadIconA(X86 *c) { RET(c, 2, 0x3002); }
static void SetCursor(X86 *c) { RET(c, 1, 0x3001); }
static void ShowCursor(X86 *c) { RET(c, 1, ARG(0) ? 0 : (uint32_t)-1); }
static void keybd_event(X86 *c) { RET(c, 4, 0); }
static void SendNotifyMessageA(X86 *c) { win32_post_message(ARG(0), ARG(1), ARG(2), ARG(3)); RET(c, 4, 1); }

/* wsprintfA (cdecl): %d %i %u %x %X %c %s %ld %lu %lx with flags, width, precision */
static void wsprintfA(X86 *c) {
    uint32_t out = ARG(0), fmt = ARG(1);
    unsigned ai = 2;
    char buf[1025];
    size_t o = 0;
    for (const char *f = gstr(fmt); *f && o < 1024; f++) {
        if (*f != '%') { buf[o++] = *f; continue; }
        char spec[32];
        size_t s = 0;
        spec[s++] = '%';
        f++;
        while (*f && strchr("-+ #0", *f) && s < 20) spec[s++] = *f++;
        while (*f >= '0' && *f <= '9' && s < 20) spec[s++] = *f++;
        if (*f == '.') { spec[s++] = *f++; while (*f >= '0' && *f <= '9' && s < 20) spec[s++] = *f++; }
        if (*f == 'l' || *f == 'h') f++;
        char conv = *f;
        if (!conv) break;
        char tmp[512];
        if (conv == 's') {
            spec[s++] = 's'; spec[s] = 0;
            uint32_t p = ARG(ai++);
            snprintf(tmp, sizeof tmp, spec, p ? gstr(p) : "(null)");
        } else if (conv == 'c') {
            spec[s++] = 'c'; spec[s] = 0;
            snprintf(tmp, sizeof tmp, spec, (int)ARG(ai++));
        } else if (strchr("diuxX", conv)) {
            spec[s++] = conv; spec[s] = 0;
            uint32_t v = ARG(ai++);
            if (conv == 'd' || conv == 'i') snprintf(tmp, sizeof tmp, spec, (int)(int32_t)v);
            else snprintf(tmp, sizeof tmp, spec, v);
        } else {
            tmp[0] = conv; tmp[1] = 0;
        }
        for (char *t = tmp; *t && o < 1024; t++) buf[o++] = *t;
    }
    buf[o] = 0;
    memcpy(M + out, buf, o + 1);
    RET_CDECL(c, (uint32_t)o);
}

/* moving the cursor makes Windows send WM_MOUSEMOVE; the game's keyboard menus rely on that */
static void SetCursorPos(X86 *c) {
    int x = (int)ARG(0), y = (int)ARG(1);
    RET(c, 2, 1);
    if (x != cur_x || y != cur_y) on_mouse(x, y, -1, 0);
}

static void GetStockObject(X86 *c) { RET(c, 1, 0x4000 + ARG(0)); }

/* one game: the cursor where the game's own mouse messages put it (the window is the screen: client and
 * screen coordinates are the same, as ClientToScreen answers); its window is always in front */
static void GetCursorPos(X86 *c) { wr32(ARG(0), (uint32_t)cur_x); wr32(ARG(0) + 4, (uint32_t)cur_y); RET(c, 1, 1); }
static void GetForegroundWindow(X86 *c) { RET(c, 0, win32_main_hwnd); }

static const Win32Export exports[] = {
    {"user32.dll!AdjustWindowRect", ok3}, {"user32.dll!BeginPaint", BeginPaint},
    {"user32.dll!ClientToScreen", ok2}, {"user32.dll!CreateWindowExA", CreateWindowExA},
    {"user32.dll!DefWindowProcA", DefWindowProcA}, {"user32.dll!DestroyWindow", DestroyWindow},
    {"user32.dll!DispatchMessageA", DispatchMessageA}, {"user32.dll!EndPaint", ok2},
    {"user32.dll!GetClientRect", GetClientRect}, {"user32.dll!GetDesktopWindow", GetDesktopWindow},
    {"user32.dll!GetKeyState", GetKeyState}, {"user32.dll!GetAsyncKeyState", GetAsyncKeyState},
    {"user32.dll!GetMessageA", GetMessageA}, {"user32.dll!PeekMessageA", PeekMessageA},
    {"user32.dll!GetSystemMetrics", GetSystemMetrics}, {"user32.dll!GetWindowLongA", zero2},
    {"user32.dll!IsIconic", zero1}, {"user32.dll!LoadCursorA", LoadCursorA}, {"user32.dll!LoadIconA", LoadIconA},
    {"user32.dll!MessageBoxA", MessageBoxA}, {"user32.dll!PostMessageA", PostMessageA},
    {"user32.dll!PostQuitMessage", PostQuitMessage}, {"user32.dll!RegisterClassA", RegisterClassA},
    {"user32.dll!SendNotifyMessageA", SendNotifyMessageA}, {"user32.dll!SetCursorPos", SetCursorPos},
    {"user32.dll!SetCursor", SetCursor}, {"user32.dll!SetFocus", ok1}, {"user32.dll!SetForegroundWindow", ok1},
    {"user32.dll!SetWindowPos", ok7}, {"user32.dll!ShowCursor", ShowCursor}, {"user32.dll!ShowWindow", ShowWindow},
    {"user32.dll!SystemParametersInfoA", ok4}, {"user32.dll!TranslateMessage", TranslateMessage},
    {"user32.dll!UpdateWindow", ok1}, {"user32.dll!keybd_event", keybd_event},
    {"user32.dll!GetActiveWindow", GetActiveWindow}, {"user32.dll!wsprintfA", wsprintfA},
    {"gdi32.dll!GetStockObject", GetStockObject}, {"gdi32.dll!SetStretchBltMode", ok2},
    {"gdi32.dll!StretchBlt", ok1},
    {"user32.dll!GetCursorPos", GetCursorPos}, {"user32.dll!ScreenToClient", ok2},
    {"user32.dll!GetForegroundWindow", GetForegroundWindow}, {"user32.dll!AdjustWindowRectEx", ok4},
    {"user32.dll!ReleaseDC", ok2},
    {0, 0}};

void win32_init_user32(void) {
    (void)zero4;
    win32_register(exports);
    host_on_key(on_key);
    host_on_mouse(on_mouse);
}
