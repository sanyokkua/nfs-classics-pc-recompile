/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * winmm.dll: joystick (one pad, id 0), multimedia timers, and waveOut (played through the dsound.c mixer).
 *
 * Guest structure offsets (32-bit Windows layouts):
 *   JOYINFOEX:   dwSize 0, dwFlags 4, dwXpos 8, dwYpos 12, dwZpos 16, dwRpos 20, dwUpos 24, dwVpos 28, dwButtons 32,
 *                dwButtonNumber 36, dwPOV 40, dwReserved1 44, dwReserved2 48 (52 bytes)
 *   JOYCAPSA:    wMid 0 (u16), wPid 2 (u16), szPname[32] 4, wXmin 36, wXmax 40, wYmin 44, wYmax 48, wZmin 52, wZmax 56,
 *                wNumButtons 60, wPeriodMin 64, wPeriodMax 68, wRmin 72, wRmax 76, wUmin 80, wUmax 84, wVmin 88,
 *                wVmax 92, wCaps 96, wMaxAxes 100, wNumAxes 104, wMaxButtons 108, szRegKey[32] 112, szOEMVxD[260] 144
 *   TIMECAPS:    wPeriodMin 0, wPeriodMax 4
 *   WAVEFORMATEX: wFormatTag 0 (u16), nChannels 2 (u16), nSamplesPerSec 4, nAvgBytesPerSec 8, nBlockAlign 12 (u16),
 *                wBitsPerSample 14 (u16)
 *   WAVEHDR:     lpData 0, dwBufferLength 4, dwBytesRecorded 8, dwUser 12, dwFlags 16, dwLoops 20, lpNext 24, reserved 28
 *   WAVEOUTCAPSA: wMid 0 (u16), wPid 2 (u16), vDriverVersion 4, szPname[32] 8, dwFormats 40, wChannels 44 (u16),
 *                wReserved1 46 (u16), dwSupport 48 (52 bytes) */
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include "win32.h"
#include "../host/host.h"

void win32_audio_add_source(void (*fn)(int32_t *acc, int frames, void *user), void *user);   /* dsound.c */

#define JOYERR_PARMS 165u
#define JOYERR_UNPLUGGED 167u
#define MMSYSERR_INVALPARAM 11u
#define MMSYSERR_NOTSUPPORTED 8u
#define MMSYSERR_NODRIVER 6u
#define MMSYSERR_ALLOCATED 4u
#define WAVERR_BADFORMAT 32u
#define WAVERR_STILLPLAYING 33u
#define WAVERR_UNPREPARED 34u

static uint64_t start_ns;
static pthread_once_t start_once = PTHREAD_ONCE_INIT;
static void start_init(void) { start_ns = host_ticks_ns(); }

/* ---- joystick */
static void default_profile(const HostJoy *p, Win32Joy *o) {
    o->x = p->lx; o->y = p->ly; o->z = p->lt; o->r = p->rx; o->u = p->ry; o->v = p->rt;
    o->buttons = p->buttons;
}
void (*win32_joy_profile)(const HostJoy *pad, Win32Joy *out) = default_profile;

static void api_joyGetNumDevs(X86 *c) { TRACE("joyGetNumDevs"); RET(c, 0, 16); }

static void api_joyGetDevCapsA(X86 *c) {
    uint32_t id = ARG(0), p = ARG(1), size = ARG(2);
    HostJoy j = {0};
    TRACE("joyGetDevCapsA id=%u", id);
    if (!p) { RET(c, 3, JOYERR_PARMS); return; }
    if (id != 0) { RET(c, 3, JOYERR_UNPLUGGED); return; }
    host_joystick(0, &j);
    if (!j.present) { RET(c, 3, JOYERR_UNPLUGGED); return; }
    uint8_t buf[404] = {0};
    memcpy(buf + 4, "Gamepad", 8);
    uint32_t v[] = {0, 65535, 0, 65535, 0, 65535, 10, 0, 0, 0, 65535, 0, 65535, 0, 65535, 3, 6, 4, 32};
    /* wXmin 36 .. wMaxButtons 108: written in field order below */
    static const int off[] = {36, 40, 44, 48, 52, 56, 60, 64, 68, 72, 76, 80, 84, 88, 92, 96, 100, 104, 108};
    for (unsigned k = 0; k < sizeof off / sizeof *off; k++) memcpy(buf + off[k], &v[k], 4);
    if (size > sizeof buf) size = sizeof buf;
    memcpy(M + p, buf, size);
    RET(c, 3, 0);
}

static void api_joyGetPosEx(X86 *c) {
    uint32_t id = ARG(0), p = ARG(1);
    HostJoy j = {0};
    if (!p || rd32(p) < 52) { RET(c, 2, JOYERR_PARMS); return; }
    if (id != 0) { RET(c, 2, id < 16 ? JOYERR_UNPLUGGED : JOYERR_PARMS); return; }
    host_joystick(0, &j);
    if (!j.present) { RET(c, 2, JOYERR_UNPLUGGED); return; }
    Win32Joy w = {0};
    win32_joy_profile(&j, &w);
    uint32_t fl = rd32(p + 4);
    wr32(p + 8, fl & 0x1 ? w.x : 0);
    wr32(p + 12, fl & 0x2 ? w.y : 0);
    wr32(p + 16, fl & 0x4 ? w.z : 0);
    wr32(p + 20, fl & 0x8 ? w.r : 0);
    wr32(p + 24, fl & 0x10 ? w.u : 0);
    wr32(p + 28, fl & 0x20 ? w.v : 0);
    wr32(p + 32, fl & 0x80 ? w.buttons : 0);
    wr32(p + 36, fl & 0x80 ? (uint32_t)__builtin_popcount(w.buttons) : 0);
    wr32(p + 40, 0xFFFF);                         /* the pad's d-pad is not exposed as a POV hat */
    wr32(p + 44, 0);
    wr32(p + 48, 0);
    if (win32_trace >= 2) TRACE("joyGetPosEx id=%u flags %x -> x %u y %u z %u r %u buttons %x", id, fl, w.x, w.y, w.z, w.r, w.buttons);
    RET(c, 2, 0);
}

/* ---- timers */
typedef struct Timer {
    unsigned id;
    uint32_t delay, cb, user;
    int periodic, killed;
    uint64_t start;                               /* when the delay starts counting (host ns) */
    struct Timer *next;
} Timer;
/* The due time of the timer callback running on this thread, 0 outside one. A one-shot timer armed inside a callback
 * counts from that due time, as on Windows, where the callback starts on time: counting from "now" added the lock wait
 * and the callback's run time to every period (one game re-arms a 10 ms one-shot from its callback: 89 instead of 100
 * ticks a second, its races 11 % slow: 29.7 instead of 33.3 steps a second). */
static __thread uint64_t tl_cb_due;
static pthread_mutex_t tm_mu = PTHREAD_MUTEX_INITIALIZER;
static Timer *timers;
static unsigned next_timer_id = 1;
static X86 *ctx_pool[64];
static int nctx_pool;

static X86 *ctx_get(void) {
    X86 *c = NULL;
    pthread_mutex_lock(&tm_mu);
    if (nctx_pool) c = ctx_pool[--nctx_pool];
    pthread_mutex_unlock(&tm_mu);
    return c ? c : x86_new_context();
}
static void ctx_put(X86 *c) {
    pthread_mutex_lock(&tm_mu);
    if (nctx_pool < 64) { ctx_pool[nctx_pool++] = c; c = NULL; }
    pthread_mutex_unlock(&tm_mu);
    (void)c;                                      /* a context beyond the pool is leaked (never more than a few timers exist) */
}
static int timer_killed(Timer *t) { return __atomic_load_n(&t->killed, __ATOMIC_ACQUIRE); }

static int timer_trace = -1;
static void *timer_thread(void *arg) {
    if (timer_trace < 0) timer_trace = pc_env("TIMER_TRACE") != NULL;
    Timer *t = arg;
    X86 *ctx = ctx_get();
    uint64_t period = (uint64_t)t->delay * 1000000ull, next = t->start + period;
    if (host_ticks_ns() > next + 10 * period) next = host_ticks_ns() + period;   /* far behind: resync */
    while (!timer_killed(t)) {
        uint64_t now = host_ticks_ns();
        while (now < next && !timer_killed(t)) {
            uint64_t d = next - now;
            host_sleep_ns(d > 5000000ull ? 5000000ull : d);
            now = host_ticks_ns();
        }
        if (timer_killed(t)) break;
        /* threads an earlier callback woke (SetEvent) run first, as they would have in the time between two timer
         * interrupts: callbacks held back (x86_hold_callbacks) and then run back to back otherwise signal an event
         * again before its thread has run (one game lost race-clock ticks that way, 2026-12-07) */
        for (int i = 0; i < 40 && __atomic_load_n(&win32_woken, __ATOMIC_SEQ_CST) > 0; i++) host_sleep_ns(100000);
        x86_lock_for_callback();
        if (timer_trace) {                        /* test: how late the callbacks run (PC_TIMER_TRACE=1) */
            static uint64_t n, sum, mx, t0;
            uint64_t late = host_ticks_ns() - next;
            if (!t0) t0 = host_ticks_ns();
            n++; sum += late; if (late > mx) mx = late;
            if (n == 1000) {
                x86_log("[winmm] timer callbacks late %.2f ms on average, %.2f ms at most, %.1f a second\n", sum / 1e9, mx / 1e6, 1e12 / (double)(host_ticks_ns() - t0));
                n = sum = mx = 0; t0 = host_ticks_ns();
            }
        }
        if (!timer_killed(t)) {
            uint32_t args[5] = {t->id, 0, t->user, 0, 0};
            x86_atomic_depth++;                   /* interrupt-time callback: runs to completion */
            tl_cb_due = next;
            x86_callback(ctx, t->cb, 5, args);
            tl_cb_due = 0;
            x86_atomic_depth--;
        }
        x86_unlock();
        if (!t->periodic) break;
        next += period;
        now = host_ticks_ns();
        if (now > next + 10 * period) next = now + period;   /* far behind: resync instead of bursting */
    }
    pthread_mutex_lock(&tm_mu);
    for (Timer **pp = &timers; *pp; pp = &(*pp)->next)
        if (*pp == t) { *pp = t->next; break; }
    pthread_mutex_unlock(&tm_mu);
    ctx_put(ctx);
    free(t);
    return NULL;
}

static void api_timeSetEvent(X86 *c) {
    uint32_t delay = ARG(0), cb = ARG(2), user = ARG(3), fu = ARG(4);
    TRACE("timeSetEvent delay=%u cb=%x flags=%x", delay, cb, fu);
    if (!cb || (fu & 0x30)) { x86_log("winmm: timeSetEvent with event/pulse not supported\n"); RET(c, 5, 0); return; }
    Timer *t = calloc(1, sizeof *t);
    t->delay = delay ? delay : 1;
    t->cb = cb; t->user = user; t->periodic = fu & 1;
    t->start = tl_cb_due ? tl_cb_due : host_ticks_ns();
    pthread_mutex_lock(&tm_mu);
    t->id = next_timer_id++;
    t->next = timers;
    timers = t;
    pthread_mutex_unlock(&tm_mu);
    uint32_t id = t->id;                          /* t may be freed by its thread once started */
    pthread_t th;
    if (pthread_create(&th, NULL, timer_thread, t)) {
        pthread_mutex_lock(&tm_mu);
        for (Timer **pp = &timers; *pp; pp = &(*pp)->next)
            if (*pp == t) { *pp = t->next; break; }
        pthread_mutex_unlock(&tm_mu);
        free(t);
        RET(c, 5, 0);
        return;
    }
    pthread_detach(th);
    RET(c, 5, id);
}

static void api_timeKillEvent(X86 *c) {
    uint32_t id = ARG(0), r = MMSYSERR_INVALPARAM;
    TRACE("timeKillEvent %u", id);
    pthread_mutex_lock(&tm_mu);
    for (Timer *t = timers; t; t = t->next)
        if (t->id == id) { __atomic_store_n(&t->killed, 1, __ATOMIC_RELEASE); r = 0; break; }
    pthread_mutex_unlock(&tm_mu);
    RET(c, 1, r);
}

static void api_timeBeginPeriod(X86 *c) { TRACE("timeBeginPeriod %u", ARG(0)); RET(c, 1, 0); }
static void api_timeEndPeriod(X86 *c) { TRACE("timeEndPeriod %u", ARG(0)); RET(c, 1, 0); }
static void api_timeGetDevCaps(X86 *c) {
    uint32_t p = ARG(0);
    TRACE("timeGetDevCaps");
    if (!p || ARG(1) < 8) { RET(c, 2, MMSYSERR_INVALPARAM); return; }
    wr32(p, 1);
    wr32(p + 4, 1000000);
    RET(c, 2, 0);
}
static void api_timeGetTime(X86 *c) {
    pthread_once(&start_once, start_init);
    RET(c, 0, (uint32_t)((host_ticks_ns() - start_ns) / 1000000ull));
}

/* ---- waveOut: one device. The queue is mixed by the dsound.c mixer; WOM_DONE callbacks run on a dispatcher thread. */
#define HWAVEOUT_VALUE 0x00BE0001u
#define WHDR_DONE 0x1u
#define WHDR_PREPARED 0x2u
#define WHDR_INQUEUE 0x10u
#define WOM_OPEN 0x3BBu
#define WOM_CLOSE 0x3BCu
#define WOM_DONE 0x3BDu
#define CALLBACK_TYPEMASK 0x70000u
#define CALLBACK_FUNCTION 0x30000u

#define WQ 64
static pthread_mutex_t wo_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wo_cv = PTHREAD_COND_INITIALIZER;
static int wo_open, wo_ch, wo_bits, wo_rate, wo_started, wo_paused;
static uint32_t wo_cb, wo_inst, wo_cbtype;
static uint32_t queue[WQ], done[WQ];
static int qn, dn;
static double wo_pos;                             /* in source frames of the head header */

static void wo_finish_head(void) {                /* wo_mu held */
    uint32_t h = queue[0];
    memmove(queue, queue + 1, sizeof(uint32_t) * (size_t)(--qn));
    wr32(h + 16, (rd32(h + 16) & ~WHDR_INQUEUE) | WHDR_DONE);
    if (dn < WQ) done[dn++] = h;
    wo_pos = 0;
    pthread_cond_signal(&wo_cv);
}

static void wo_source(int32_t *acc, int frames, void *user) {
    (void)user;
    pthread_mutex_lock(&wo_mu);
    if (wo_open && !wo_paused) {
        int bl = wo_ch * (wo_bits / 8);
        double step = (double)wo_rate / 44100.0;
        for (int i = 0; i < frames && qn > 0;) {
            uint32_t h = queue[0], data = rd32(h), nfr = rd32(h + 4) / (uint32_t)bl;
            if (wo_pos >= nfr) { wo_finish_head(); continue; }
            uint32_t i0 = (uint32_t)wo_pos, i1 = i0 + 1 < nfr ? i0 + 1 : i0;
            float fr = (float)(wo_pos - i0), s[2][2];
            for (int k = 0; k < 2; k++) {
                uint32_t idx = k ? i1 : i0;
                for (int ch = 0; ch < 2; ch++) {
                    int cc = wo_ch == 2 ? ch : 0;
                    const uint8_t *p = M + data + idx * (uint32_t)bl;
                    if (wo_bits == 8) s[k][ch] = (float)((int)p[cc] - 128) * 256.0f;
                    else { int16_t v; memcpy(&v, p + 2 * cc, 2); s[k][ch] = (float)v; }
                }
            }
            acc[2 * i] += (int32_t)(s[0][0] + (s[1][0] - s[0][0]) * fr);
            acc[2 * i + 1] += (int32_t)(s[0][1] + (s[1][1] - s[0][1]) * fr);
            wo_pos += step;
            i++;
        }
        if (qn > 0 && wo_pos >= rd32(queue[0] + 4) / (uint32_t)bl) wo_finish_head();
    }
    pthread_mutex_unlock(&wo_mu);
}

static void *wo_dispatcher(void *arg) {
    (void)arg;
    X86 *ctx = x86_new_context();
    for (;;) {
        uint32_t list[WQ], cb, inst, type;
        int n;
        pthread_mutex_lock(&wo_mu);
        while (!dn) pthread_cond_wait(&wo_cv, &wo_mu);
        n = dn; memcpy(list, done, sizeof(uint32_t) * (size_t)n); dn = 0;
        cb = wo_cb; inst = wo_inst; type = wo_cbtype;
        pthread_mutex_unlock(&wo_mu);
        if (type != CALLBACK_FUNCTION || !cb) continue;
        x86_lock_for_callback();
        for (int k = 0; k < n; k++) {
            uint32_t args[5] = {HWAVEOUT_VALUE, WOM_DONE, inst, list[k], 0};
            x86_atomic_depth++;                   /* interrupt-time callback: runs to completion */
            x86_callback(ctx, cb, 5, args);
            x86_atomic_depth--;
        }
        x86_unlock();
    }
    return NULL;
}

static void api_waveOutGetNumDevs(X86 *c) { TRACE("waveOutGetNumDevs"); RET(c, 0, 1); }

static void api_waveOutGetDevCapsA(X86 *c) {
    uint32_t id = ARG(0), p = ARG(1), size = ARG(2);
    TRACE("waveOutGetDevCapsA id=%u", id);
    if (id != 0 && id != 0xFFFFFFFFu) { RET(c, 3, MMSYSERR_NODRIVER); return; }
    if (!p) { RET(c, 3, MMSYSERR_INVALPARAM); return; }
    uint8_t buf[52] = {0};
    uint16_t mid = 1, pid = 1, ch = 2;
    uint32_t ver = 0x0100, formats = 0xFFF;       /* 11.025/22.05/44.1/48 kHz, mono/stereo, 8/16 bit (WAVE_FORMAT_*) */
    memcpy(buf, &mid, 2); memcpy(buf + 2, &pid, 2); memcpy(buf + 4, &ver, 4);
    memcpy(buf + 8, "Host Audio", 11);
    memcpy(buf + 40, &formats, 4); memcpy(buf + 44, &ch, 2);
    if (size > sizeof buf) size = sizeof buf;
    memcpy(M + p, buf, size);
    RET(c, 3, 0);
}

static void api_waveOutOpen(X86 *c) {
    uint32_t phwo = ARG(0), dev = ARG(1), fmt = ARG(2), cb = ARG(3), inst = ARG(4), flags = ARG(5);
    TRACE("waveOutOpen dev=%u fmt=%x flags=%x", dev, fmt, flags);
    if (dev != 0 && dev != 0xFFFFFFFFu) { RET(c, 6, MMSYSERR_NODRIVER); return; }
    if (!fmt) { RET(c, 6, MMSYSERR_INVALPARAM); return; }
    int ch = rd16(fmt + 2), bits = rd16(fmt + 14);
    uint32_t rate = rd32(fmt + 4);
    TRACE("waveOutOpen format tag %u, %d ch, %u Hz, %d bit", rd16(fmt), ch, rate, bits);
    if (rd16(fmt) != 1 || (ch != 1 && ch != 2) || (bits != 8 && bits != 16) || rate < 100) { RET(c, 6, WAVERR_BADFORMAT); return; }
    if (flags & 0x1) { RET(c, 6, 0); return; }    /* WAVE_FORMAT_QUERY */
    pthread_mutex_lock(&wo_mu);
    if (wo_open) { pthread_mutex_unlock(&wo_mu); RET(c, 6, MMSYSERR_ALLOCATED); return; }
    wo_open = 1; wo_ch = ch; wo_bits = bits; wo_rate = (int)rate;
    wo_cb = cb; wo_inst = inst; wo_cbtype = flags & CALLBACK_TYPEMASK;
    wo_paused = 0; wo_pos = 0; qn = 0; dn = 0;
    int first = !wo_started;
    wo_started = 1;
    pthread_mutex_unlock(&wo_mu);
    if (first) {
        pthread_t th;
        if (pthread_create(&th, NULL, wo_dispatcher, NULL) == 0) pthread_detach(th);
        win32_audio_add_source(wo_source, NULL);
    }
    if (phwo) wr32(phwo, HWAVEOUT_VALUE);
    if (wo_cbtype == CALLBACK_FUNCTION && cb) {   /* WOM_OPEN, called directly (we hold the guest lock) */
        uint32_t args[5] = {HWAVEOUT_VALUE, WOM_OPEN, inst, 0, 0};
        x86_callback(c, cb, 5, args);
    }
    RET(c, 6, 0);
}

/* WAVEHDR dwFlags is read/written under wo_mu, as the mixer thread also changes it */
static void api_waveOutPrepareHeader(X86 *c) {
    uint32_t h = ARG(1);
    TRACE("waveOutPrepareHeader hdr=%x", h);
    if (!h) { RET(c, 3, MMSYSERR_INVALPARAM); return; }
    pthread_mutex_lock(&wo_mu);
    wr32(h + 16, (rd32(h + 16) | WHDR_PREPARED) & ~WHDR_DONE);
    pthread_mutex_unlock(&wo_mu);
    RET(c, 3, 0);
}
static void api_waveOutUnprepareHeader(X86 *c) {
    uint32_t h = ARG(1), r = 0;
    TRACE("waveOutUnprepareHeader hdr=%x", h);
    if (!h) { RET(c, 3, MMSYSERR_INVALPARAM); return; }
    pthread_mutex_lock(&wo_mu);
    if (rd32(h + 16) & WHDR_INQUEUE) r = WAVERR_STILLPLAYING;
    else wr32(h + 16, rd32(h + 16) & ~WHDR_PREPARED);
    pthread_mutex_unlock(&wo_mu);
    RET(c, 3, r);
}
static void api_waveOutWrite(X86 *c) {
    uint32_t h = ARG(1), r = 0;
    TRACE("waveOutWrite hdr=%x len=%u", h, h ? rd32(h + 4) : 0);
    if (!h) { RET(c, 3, MMSYSERR_INVALPARAM); return; }
    pthread_mutex_lock(&wo_mu);
    uint32_t fl = rd32(h + 16);
    if (!(fl & WHDR_PREPARED)) r = WAVERR_UNPREPARED;
    else if (fl & WHDR_INQUEUE) r = WAVERR_STILLPLAYING;
    else if (qn >= WQ) r = MMSYSERR_ALLOCATED;
    else {
        wr32(h + 16, (fl | WHDR_INQUEUE) & ~WHDR_DONE);
        queue[qn++] = h;
    }
    pthread_mutex_unlock(&wo_mu);
    RET(c, 3, r);
}
static void api_waveOutReset(X86 *c) {
    TRACE("waveOutReset");
    pthread_mutex_lock(&wo_mu);
    while (qn > 0) wo_finish_head();
    pthread_mutex_unlock(&wo_mu);
    RET(c, 1, 0);
}
static void api_waveOutClose(X86 *c) {
    TRACE("waveOutClose");
    pthread_mutex_lock(&wo_mu);
    if (qn > 0) { pthread_mutex_unlock(&wo_mu); RET(c, 1, WAVERR_STILLPLAYING); return; }
    wo_open = 0;
    uint32_t cb = wo_cb, inst = wo_inst, type = wo_cbtype;
    pthread_mutex_unlock(&wo_mu);
    if (type == CALLBACK_FUNCTION && cb) {
        uint32_t args[5] = {HWAVEOUT_VALUE, WOM_CLOSE, inst, 0, 0};
        x86_callback(c, cb, 5, args);
    }
    RET(c, 1, 0);
}

/* PlaySoundA (a community patch: its screenshot key's click): not played; reported as played */
static void api_PlaySoundA(X86 *c) {
    TRACE("PlaySoundA %08x %08x %08x: not played", ARG(0), ARG(1), ARG(2));
    RET(c, 3, 1);
}

void win32_init_winmm(void) {
    static const Win32Export exports[] = {
        {"winmm.dll!joyGetNumDevs", api_joyGetNumDevs},
        {"winmm.dll!joyGetDevCapsA", api_joyGetDevCapsA},
        {"winmm.dll!joyGetPosEx", api_joyGetPosEx},
        {"winmm.dll!timeBeginPeriod", api_timeBeginPeriod},
        {"winmm.dll!timeEndPeriod", api_timeEndPeriod},
        {"winmm.dll!timeGetDevCaps", api_timeGetDevCaps},
        {"winmm.dll!timeSetEvent", api_timeSetEvent},
        {"winmm.dll!timeKillEvent", api_timeKillEvent},
        {"winmm.dll!timeGetTime", api_timeGetTime},
        {"winmm.dll!waveOutGetNumDevs", api_waveOutGetNumDevs},
        {"winmm.dll!waveOutGetDevCapsA", api_waveOutGetDevCapsA},
        {"winmm.dll!waveOutOpen", api_waveOutOpen},
        {"winmm.dll!waveOutPrepareHeader", api_waveOutPrepareHeader},
        {"winmm.dll!waveOutUnprepareHeader", api_waveOutUnprepareHeader},
        {"winmm.dll!waveOutWrite", api_waveOutWrite},
        {"winmm.dll!waveOutReset", api_waveOutReset},
        {"winmm.dll!waveOutClose", api_waveOutClose},
        {"winmm.dll!PlaySoundA", api_PlaySoundA},
        {0, 0},
    };
    pthread_once(&start_once, start_init);
    win32_register(exports);
}
