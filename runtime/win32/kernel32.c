/* SPDX-License-Identifier: GPL-3.0-or-later
 * kernel32.dll for Windows 9x games: files (in the game and save folders), memory, threads and synchronisation, time,
 * TLS, console. Blocking calls release the guest lock while they wait. */
#include "win32.h"
#include "../host/host.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define INVALID_HANDLE 0xffffffffu
#define WAIT_OBJECT_0 0u
#define WAIT_TIMEOUT 258u
#define WAIT_FAILED 0xffffffffu
#define INFINITE 0xffffffffu
enum { ERROR_FILE_NOT_FOUND = 2, ERROR_PATH_NOT_FOUND = 3, ERROR_ACCESS_DENIED = 5, ERROR_INVALID_HANDLE = 6,
       ERROR_NO_MORE_FILES = 18, ERROR_ALREADY_EXISTS = 183, ERROR_CALL_NOT_IMPLEMENTED = 120 };

/* ---- waitable objects */
typedef struct Waitable {
    pthread_mutex_t m;
    pthread_cond_t cv;
    int signaled, manual;          /* event */
    int is_mutex;
    uint32_t owner, count;         /* mutex: owning thread id, recursion */
    int is_thread;                 /* thread: signaled when it ends */
    int waiters, granted;          /* auto-reset event: threads blocked on it, signals already handed to them */
    int is_sem; uint32_t max;      /* semaphore: count is its count, max its maximum */
} Waitable;

static Waitable *waitable_new(void) {
    Waitable *w = calloc(1, sizeof *w);
    pthread_mutex_init(&w->m, NULL);
    pthread_cond_init(&w->cv, NULL);
    return w;
}

/* As on Windows, setting an auto-reset event that a thread waits on releases that thread and leaves the event
 * unsignaled: a second SetEvent before the thread runs counts again. (Keeping the event set until the woken thread ran
 * made two quick signals one: NFS2's timer thread lost race-clock ticks, 2026-12-07.) */
volatile int win32_woken;
static void waitable_signal(Waitable *w) {
    pthread_mutex_lock(&w->m);
    if (!w->manual && !w->is_thread && !w->is_mutex && w->waiters > w->granted) { w->granted++; __atomic_add_fetch(&win32_woken, 1, __ATOMIC_SEQ_CST); }
    else w->signaled = 1;
    pthread_cond_broadcast(&w->cv);
    pthread_mutex_unlock(&w->m);
}

/* ---- threads */
typedef struct GThread {
    Waitable w;                    /* first: a thread handle is waitable */
    pthread_t pt;
    X86 *ctx;
    uint32_t id, start, param, tib;
    int suspended;
    int woken;                     /* released by a SetEvent, not yet holding the guest lock (win32_woken) */
    pthread_mutex_t sm;
    pthread_cond_t scv;
    jmp_buf exit_jmp;
    uint32_t exit_code;
    volatile int killed;           /* TerminateThread: leaves at the next point it gets the guest lock */
    Waitable *waiting_on;
} GThread;

static __thread GThread *self;
static uint32_t next_tid = 0x1000;
#define TLS_SLOTS 64
static __thread uint32_t tls_values[TLS_SLOTS];
static uint8_t tls_used[TLS_SLOTS];
X86 *win32_main_ctx;

static uint32_t thread_id(void) { return self ? self->id : 0x0fff; }
uint32_t win32_current_thread_id(void) { return thread_id(); }

static uint32_t make_tib(uint32_t stack_top, uint32_t stack_size, uint32_t tid) {
    uint32_t tib = x86_alloc(0x1000, 4096);
    wr32(tib + 0x00, 0xffffffffu);   /* SEH chain end */
    wr32(tib + 0x04, stack_top);
    wr32(tib + 0x08, stack_top - stack_size);
    wr32(tib + 0x18, tib);
    wr32(tib + 0x20, 0x0f00);        /* process id */
    wr32(tib + 0x24, tid);
    return tib;
}

/* a terminated thread leaves when it next holds the guest lock (never while another thread is inside guest code) */
static void check_killed(void) {
    if (self && self->killed) longjmp(self->exit_jmp, 1);
}
static void poll_hook(X86 *c) { (void)c; check_killed(); }

/* blocking helpers: drop the guest lock around a host wait */
static void unlocked_sleep_ns(uint64_t ns) { x86_unlock(); host_sleep_ns(ns); x86_lock(); check_killed(); }
void win32_unlocked_sleep_ns(uint64_t ns) { unlocked_sleep_ns(ns); }

/* the wait itself, without the guest lock (the caller has released it) */
static uint32_t wait_one_unlocked(Waitable *w, uint32_t ms) {
    struct timespec dl;
    if (ms != INFINITE) {
        clock_gettime(CLOCK_REALTIME, &dl);
        uint64_t ns = (uint64_t)dl.tv_nsec + (uint64_t)ms * 1000000ull;
        dl.tv_sec += ns / 1000000000ull;
        dl.tv_nsec = ns % 1000000000ull;
    }
    uint32_t r = WAIT_OBJECT_0;
    pthread_mutex_lock(&w->m);
    if (self) self->waiting_on = w;
    w->waiters++;
    for (;;) {
        if (self && self->killed) break;
        if (w->is_mutex) {
            if (!w->count || w->owner == thread_id()) { w->owner = thread_id(); w->count++; break; }
        } else if (w->is_sem) {
            if (w->count) { w->count--; break; }
        } else if (w->granted) {
            w->granted--;
            if (self) self->woken = 1;
            else __atomic_sub_fetch(&win32_woken, 1, __ATOMIC_SEQ_CST);
            break;
        } else if (w->signaled) {
            if (!w->manual && !w->is_thread) w->signaled = 0;
            break;
        }
        if (ms == 0) { r = WAIT_TIMEOUT; break; }
        if (ms == INFINITE) pthread_cond_wait(&w->cv, &w->m);
        else if (pthread_cond_timedwait(&w->cv, &w->m, &dl) == ETIMEDOUT && !w->granted) { r = WAIT_TIMEOUT; break; }
    }
    w->waiters--;
    if (w->granted > w->waiters) { w->granted--; w->signaled = 1; __atomic_sub_fetch(&win32_woken, 1, __ATOMIC_SEQ_CST); }   /* a killed waiter's signal stays with the event */
    if (self) self->waiting_on = NULL;
    pthread_mutex_unlock(&w->m);
    return r;
}

static uint32_t wait_one(Waitable *w, uint32_t ms) {
    x86_unlock();
    uint32_t r = wait_one_unlocked(w, ms);
    x86_lock();
    if (self && self->woken) { self->woken = 0; __atomic_sub_fetch(&win32_woken, 1, __ATOMIC_SEQ_CST); }
    check_killed();
    return r;
}

static Waitable *waitable_of(uint32_t h) {
    Handle *p = handle_get(h, 0);
    if (!p) return NULL;
    if (p->type == H_EVENT || p->type == H_MUTEX || p->type == H_THREAD) return p->obj;
    return NULL;
}

static void *thread_main(void *arg) {
    GThread *t = arg;
    self = t;
    x86_fs_base = t->tib;
    pthread_mutex_lock(&t->sm);
    while (t->suspended) pthread_cond_wait(&t->scv, &t->sm);
    pthread_mutex_unlock(&t->sm);
    x86_lock();
    if (!setjmp(t->exit_jmp) && !t->killed) {
        uint32_t a = t->param;
        t->exit_code = x86_callback(t->ctx, t->start, 1, &a);
    }
    x86_unlock();
    waitable_signal(&t->w);
    return NULL;
}

static void CreateThread(X86 *c) {
    uint32_t start = ARG(2), param = ARG(3), flags = ARG(4), ptid = ARG(5);
    GThread *t = calloc(1, sizeof *t);
    pthread_mutex_init(&t->w.m, NULL);
    pthread_cond_init(&t->w.cv, NULL);
    t->w.is_thread = 1;
    t->id = __atomic_fetch_add(&next_tid, 4, __ATOMIC_SEQ_CST);
    t->ctx = x86_new_context();
    t->tib = make_tib(t->ctx->r[ESP] + 64, X86_STACK_SIZE, t->id);
    t->start = start;
    t->param = param;
    t->suspended = flags & 4;
    pthread_mutex_init(&t->sm, NULL);
    pthread_cond_init(&t->scv, NULL);
    TRACE("CreateThread start %08x param %08x flags %x -> tid %x", start, param, flags, t->id);
    if (ptid) wr32(ptid, t->id);
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 8 << 20);
    pthread_attr_set_qos_class_np(&at, QOS_CLASS_USER_INTERACTIVE, 0);    /* as the game thread (host.cpp) */
    pthread_create(&t->pt, &at, thread_main, t);
    RET(c, 6, handle_new(H_THREAD, t));
}

static void ResumeThread(X86 *c) {
    Handle *h = handle_get(ARG(0), H_THREAD);
    uint32_t prev = 0;
    if (h) {
        GThread *t = h->obj;
        pthread_mutex_lock(&t->sm);
        prev = t->suspended ? 1 : 0;
        t->suspended = 0;
        pthread_cond_broadcast(&t->scv);
        pthread_mutex_unlock(&t->sm);
    }
    RET(c, 1, prev);
}

static void ExitThread(X86 *c) {
    if (!self) { x86_log("[kernel32] ExitThread on the main thread\n"); host_quit((int)ARG(0)); }
    self->exit_code = ARG(0);
    longjmp(self->exit_jmp, 1);
}

static void TerminateThread(X86 *c) {
    Handle *h = handle_get(ARG(0), H_THREAD);
    TRACE("TerminateThread %08x code %u", ARG(0), ARG(1));
    if (!h) { RET(c, 2, 0); return; }
    GThread *t = h->obj;
    if (t == self) { self->exit_code = ARG(1); longjmp(self->exit_jmp, 1); }
    t->exit_code = ARG(1);
    t->killed = 1;
    pthread_mutex_lock(&t->sm);                   /* a suspended thread leaves without running */
    t->suspended = 0;
    pthread_cond_broadcast(&t->scv);
    pthread_mutex_unlock(&t->sm);
    Waitable *w = t->waiting_on;                  /* a waiting one wakes up and leaves */
    if (w) { pthread_mutex_lock(&w->m); pthread_cond_broadcast(&w->cv); pthread_mutex_unlock(&w->m); }
    RET(c, 2, 1);
}

static void ExitProcess(X86 *c) {
    /* the caller and what looks like return addresses into the game's code above it (who quit) */
    char ra[96] = "";
    for (uint32_t p = c->r[ESP] + 4, n = 0; p < c->r[ESP] + 4 + 4 * 256 && n < 8; p += 4) {
        uint32_t v = rd32(p);
        if (v >= 0x401000u && v < 0x600000u) { size_t l = strlen(ra); snprintf(ra + l, sizeof ra - l, " %08x", v); n++; }
    }
    x86_log("[kernel32] ExitProcess(%u) from %08x, then%s\n", ARG(0), rd32(c->r[ESP]), ra);
    host_quit((int)ARG(0));
    x86_unlock();
    for (;;) pause();
}

static void GetCurrentThreadId(X86 *c) { RET(c, 0, thread_id()); }
static void GetCurrentProcessId(X86 *c) { RET(c, 0, 0x0f00); }
static void GetCurrentThread(X86 *c) { RET(c, 0, 0xfffffffeu); }
static void GetCurrentProcess(X86 *c) { RET(c, 0, 0xffffffffu); }
static void GetThreadPriority(X86 *c) { RET(c, 1, 0); }
static void SetThreadPriority(X86 *c) { RET(c, 2, 1); }
static void SetPriorityClass(X86 *c) { RET(c, 2, 1); }

static void DuplicateHandle(X86 *c) {
    uint32_t src = ARG(1), out = ARG(3);
    uint32_t h = src;
    if (src == 0xfffffffeu) {          /* the current thread: a real handle to it */
        if (self) {
            for (unsigned k = 0x100; k < 0x100 + 4 * 4096; k += 4) {
                Handle *p = handle_get(k, H_THREAD);
                if (p && p->obj == self) { h = k; break; }
            }
        } else {
            static GThread main_thread;
            main_thread.id = 0x0fff;
            h = handle_new(H_THREAD, &main_thread);
        }
    }
    if (out) wr32(out, h);
    RET(c, 7, 1);
}

static void CloseHandle(X86 *c) {
    uint32_t h = ARG(0);
    Handle *p = handle_get(h, 0);
    if (p && p->type == H_FILE) close((int)(intptr_t)p->obj);
    if (p && p->type != H_THREAD && p->type != H_STD) handle_close(h);
    RET(c, 1, p ? 1 : 0);
}

/* ---- events and mutexes */
static void CreateEventA(X86 *c) {
    Waitable *w = waitable_new();
    w->manual = ARG(1) != 0;
    w->signaled = ARG(2) != 0;
    uint32_t h = handle_new(H_EVENT, w);
    TRACE("CreateEventA manual %u initial %u -> %x", ARG(1), ARG(2), h);
    RET(c, 4, h);
}

static void SetEvent(X86 *c) {
    Waitable *w = waitable_of(ARG(0));
    if (w) waitable_signal(w);
    RET(c, 1, w != NULL);
}

/* ResetEvent: unsignaled (signals already handed to waiting threads stay theirs). PulseEvent: releases the threads
 * waiting now (one for an auto-reset event) and leaves the event unsignaled. */
static void ResetEvent(X86 *c) {
    Waitable *w = waitable_of(ARG(0));
    if (w) { pthread_mutex_lock(&w->m); w->signaled = 0; pthread_mutex_unlock(&w->m); }
    RET(c, 1, w != NULL);
}
static void PulseEvent(X86 *c) {
    Waitable *w = waitable_of(ARG(0));
    if (w) {
        /* the pulse is handed to the threads waiting now, as a signal each (all of them for a manual-reset event, one
         * for an auto-reset one); setting and resetting the event instead lost the wake-up when the woken thread
         * looked after the reset (NFS III's FILE_startdevice hand-shake hung, 2026-12-07) */
        pthread_mutex_lock(&w->m);
        int n = w->waiters - w->granted;
        if (!w->manual && n > 1) n = 1;
        if (n > 0) { w->granted += n; __atomic_add_fetch(&win32_woken, n, __ATOMIC_SEQ_CST); pthread_cond_broadcast(&w->cv); }
        w->signaled = 0;
        pthread_mutex_unlock(&w->m);
    }
    RET(c, 1, w != NULL);
}

static void CreateMutexA(X86 *c) {
    Waitable *w = waitable_new();
    w->is_mutex = 1;
    if (ARG(1)) { w->owner = thread_id(); w->count = 1; }
    /* a new mutex (the only kind here: one process): last error 0, as Windows sets it. A single-instance check reads
     * GetLastError() == ERROR_ALREADY_EXISTS after it (NFS High Stakes quit on its second start: an earlier
     * CreateDirectoryA had left 183) */
    win32_set_last_error(0);
    RET(c, 3, handle_new(H_MUTEX, w));
}

static void ReleaseMutex(X86 *c) {
    Waitable *w = waitable_of(ARG(0));
    int ok = 0;
    if (w && w->is_mutex) {
        pthread_mutex_lock(&w->m);
        if (w->count && w->owner == thread_id()) {
            ok = 1;
            if (!--w->count) { w->owner = 0; pthread_cond_broadcast(&w->cv); }
        }
        pthread_mutex_unlock(&w->m);
    }
    RET(c, 1, ok);
}

/* semaphores (NFS Porsche Unleashed 1.0): a count each wait takes one of, ReleaseSemaphore gives back */
static void CreateSemaphoreA(X86 *c) {
    Waitable *w = waitable_new();
    w->is_sem = 1;
    w->count = ARG(1);
    w->max = ARG(2);
    win32_set_last_error(0);
    RET(c, 4, handle_new(H_MUTEX, w));
}
static void ReleaseSemaphore(X86 *c) {
    Waitable *w = waitable_of(ARG(0));
    int ok = 0;
    if (w && w->is_sem) {
        pthread_mutex_lock(&w->m);
        if (ARG(2)) wr32(ARG(2), w->count);
        if (w->count + ARG(1) <= w->max) { w->count += ARG(1); ok = 1; pthread_cond_broadcast(&w->cv); }
        pthread_mutex_unlock(&w->m);
    }
    RET(c, 3, ok);
}

static void WaitForSingleObject(X86 *c) {
    uint32_t h = ARG(0), ms = ARG(1);
    Waitable *w = waitable_of(h);
    RET(c, 2, w ? wait_one(w, ms) : WAIT_FAILED);
}

static void WaitForMultipleObjectsEx(X86 *c) {
    uint32_t n = ARG(0), hs = ARG(1), all = ARG(2), ms = ARG(3);
    TRACE("WaitForMultipleObjectsEx n %u first %x all %u ms %d", n, n ? rd32(hs) : 0, all, (int)ms);
    for (unsigned k = 0; k < n; k++)
        if (!waitable_of(rd32(hs + 4 * k))) {          /* Windows fails at once on an invalid handle */
            win32_set_last_error(6);                   /* ERROR_INVALID_HANDLE */
            RET(c, 5, WAIT_FAILED);
            return;
        }
    if (n == 1) {                                      /* one object: a blocking wait */
        RET(c, 5, wait_one(waitable_of(rd32(hs)), ms));
        return;
    }
    /* several: checked every millisecond without the guest lock (taking it at each check would make the game
     * thread hand it over a thousand times a second per waiting thread) */
    Waitable *ws[64];
    if (n > 64) n = 64;
    for (unsigned k = 0; k < n; k++) ws[k] = waitable_of(rd32(hs + 4 * k));
    uint64_t end = ms == INFINITE ? UINT64_MAX : host_ticks_ns() + (uint64_t)ms * 1000000ull;
    uint32_t r;
    x86_unlock();
    for (;;) {
        unsigned ready = 0, first = n;
        for (unsigned k = 0; k < n; k++)
            if (wait_one_unlocked(ws[k], 0) == WAIT_OBJECT_0) {
                ready++;
                if (first == n) first = k;
                if (!all) break;
            }
        if ((!all && first < n) || (all && ready == n)) { r = WAIT_OBJECT_0 + (all ? 0 : first); break; }
        if (host_ticks_ns() >= end || (self && self->killed)) { r = WAIT_TIMEOUT; break; }
        host_sleep_ns(1000000);
    }
    x86_lock();
    check_killed();
    RET(c, 5, r);
}

static void SleepEx(X86 *c) {
    uint32_t ms = ARG(0);
    if (ms == INFINITE) ms = 1000000;
    unlocked_sleep_ns(ms ? (uint64_t)ms * 1000000ull : 0);
    RET(c, 2, 0);
}

static void Sleep(X86 *c) {
    uint32_t ms = ARG(0);
    unlocked_sleep_ns((uint64_t)ms * 1000000ull);
    RET(c, 1, 0);
}

/* ---- time */
/* NFSPC_TEST_TICK_CALLERS="addr,..." (test aid, hex return addresses): those calls get a fixed count (games that seed
 * a random choice with GetTickCount, such as NFS Porsche Unleashed's opponents: a repeatable race) */
static void GetTickCount(X86 *c) {
    static int n = -1;
    static uint32_t fixed[16];
    if (n < 0) {
        n = 0;
        for (const char *p = getenv("NFSPC_TEST_TICK_CALLERS"); p && *p && n < 16;) {
            fixed[n++] = (uint32_t)strtoul(p, (char **)&p, 16);
            if (*p == ',') p++; else break;
        }
    }
    uint32_t ra = rd32(c->r[ESP]);
    for (int k = 0; k < n; k++)
        if (fixed[k] == ra) { RET(c, 0, 1000000u); return; }
    RET(c, 0, (uint32_t)(host_ticks_ns() / 1000000ull));
}

/* NFSPC_TEST_CLOCK=<unix seconds> (test aid): GetLocalTime gives that time (games that seed rand with the time of day,
 * such as NFS Porsche Unleashed's srand(time()) at each race: a repeatable race) */
static void GetLocalTime(X86 *c) {
    uint32_t st = ARG(0);
    time_t t = getenv("NFSPC_TEST_CLOCK") ? (time_t)atoll(getenv("NFSPC_TEST_CLOCK")) : time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    if (getenv("NFSPC_TEST_CLOCK")) ts.tv_nsec = 0;
    wr16(st + 0, (uint16_t)(tm.tm_year + 1900));
    wr16(st + 2, (uint16_t)(tm.tm_mon + 1));
    wr16(st + 4, (uint16_t)tm.tm_wday);
    wr16(st + 6, (uint16_t)tm.tm_mday);
    wr16(st + 8, (uint16_t)tm.tm_hour);
    wr16(st + 10, (uint16_t)tm.tm_min);
    wr16(st + 12, (uint16_t)tm.tm_sec);
    wr16(st + 14, (uint16_t)(ts.tv_nsec / 1000000));
    RET(c, 1, 0);
}

static void GetTimeZoneInformation(X86 *c) { memset(M + ARG(0), 0, 172); RET(c, 1, 0); }

/* ---- memory */
static void GlobalAlloc(X86 *c) {
    uint32_t size = ARG(1);
    uint32_t a = x86_alloc(size, 16);
    TRACE("GlobalAlloc %x %u -> %08x", ARG(0), size, a);
    RET(c, 2, a);
}
static void GlobalFree(X86 *c) { x86_free(ARG(0)); RET(c, 1, 0); }
static void GlobalLock(X86 *c) { RET(c, 1, ARG(0)); }
static void GlobalUnlock(X86 *c) { RET(c, 1, 0); }
static void LocalAlloc(X86 *c) { RET(c, 2, x86_alloc(ARG(1), 16)); }
static void LocalFree(X86 *c) { x86_free(ARG(0)); RET(c, 1, 0); }

static void GlobalMemoryStatus(X86 *c) {
    uint32_t p = ARG(0);
    wr32(p + 0, 32);
    wr32(p + 4, 10);                   /* load % */
    wr32(p + 8, 64u << 20);            /* total phys: 64 MB, a big 1996 PC */
    wr32(p + 12, 48u << 20);
    wr32(p + 16, 128u << 20);
    wr32(p + 20, 96u << 20);
    wr32(p + 24, 2047u << 20);
    wr32(p + 28, 1536u << 20);
    RET(c, 1, 0);
}

/* ---- TLS */
static void TlsAlloc(X86 *c) {
    for (unsigned k = 0; k < TLS_SLOTS; k++)
        if (!tls_used[k]) { tls_used[k] = 1; RET(c, 0, k); return; }
    RET(c, 0, 0xffffffffu);
}
static void TlsFree(X86 *c) { if (ARG(0) < TLS_SLOTS) tls_used[ARG(0)] = 0; RET(c, 1, 1); }
static void TlsGetValue(X86 *c) { win32_set_last_error(0); RET(c, 1, ARG(0) < TLS_SLOTS ? tls_values[ARG(0)] : 0); }
static void TlsSetValue(X86 *c) { if (ARG(0) < TLS_SLOTS) tls_values[ARG(0)] = ARG(1); RET(c, 2, ARG(0) < TLS_SLOTS); }

/* ---- files */
static int fd_of(uint32_t h) {
    Handle *p = handle_get(h, H_FILE);
    return p ? (int)(intptr_t)p->obj : -1;
}

/* Folders a game reads from its CD (game_cd_dirs, a game's own files may define it; NULL-terminated, relative to the
 * game folder, backslashes): writing there fails as on the disc. NFS SE writes simdata\carspecs\By_R&T at each race
 * start and, when that succeeds, zeroes a field of the player's car spec (the car barely moves): a copy-protection
 * trap that the read-only CD never springs. */
__attribute__((weak)) const char *const game_cd_dirs[] = { NULL };
int win32_cd_path(const char *name) {
    const char *g = name;
    if (g[0] && g[1] == ':') g += 2;
    while (*g == '\\' || *g == '/' || (g[0] == '.' && (g[1] == '\\' || g[1] == '/'))) g += g[0] == '.' ? 2 : 1;
    for (int i = 0; game_cd_dirs[i]; i++) {
        size_t n = strlen(game_cd_dirs[i]);
        if (!strncasecmp(g, game_cd_dirs[i], n) && (g[n] == '\\' || g[n] == '/')) return 1;
    }
    return 0;
}

/* ---- Skip Intro Movies (win32.h) */
static const char *const *intro_movies;
static volatile int skip_intro;
static const char *const k_off_on[] = { "Off", "On" }, *const k_01[] = { "0", "1" };
static void apply_skip_intro(int c, int at_start) {
    setenv("NFSPC_SKIP_INTRO", k_01[c], !at_start);       /* a variable set by hand wins at start */
    const char *v = getenv("NFSPC_SKIP_INTRO");
    skip_intro = v && atoi(v) != 0;
}
void win32_skip_intro_movies(const char *const *names) {
    static const OverlayOption row = { .page = "Display", .label = "Skip Intro Movies",
        .help = "The logo and intro movies at the start are not played (the game goes straight to its title or menu).",
        .where = "The next start.", .choices = k_off_on, .n = 2, .def = 0, .restart = 1, .key = "skip_intro",
        .values = k_01, .apply = apply_skip_intro };
    intro_movies = names;
    host_add_option(&row);
    apply_skip_intro(0, 1);
}
static int intro_movie(const char *name) {
    if (!skip_intro || !intro_movies) return 0;
    const char *b = name;
    for (const char *q = name; *q; q++) if (*q == '\\' || *q == '/' || *q == ':') b = q + 1;
    for (int i = 0; intro_movies[i]; i++)
        if (!strcasecmp(b, intro_movies[i])) return 1;
    return 0;
}

static void CreateFileA(X86 *c) {
    const char *name = gstr(ARG(0));
    uint32_t acc = ARG(1), disp = ARG(4);
    if (!(acc & 0x40000000u) && intro_movie(name)) {
        x86_log("[win32] Skip Intro Movies: %s not opened\n", name);
        win32_set_last_error(ERROR_FILE_NOT_FOUND);
        RET(c, 7, INVALID_HANDLE);
        return;
    }
    if (!strncasecmp(name, "COM", 3) || !strncasecmp(name, "\\\\.\\", 4) || !strncasecmp(name, "LPT", 3)) {
        win32_set_last_error(ERROR_FILE_NOT_FOUND);
        RET(c, 7, INVALID_HANDLE);
        return;
    }
    char path[1024];
    /* NUL is Windows' null device (in any folder, with any extension): opening it always works, reads give nothing and
     * writes are dropped. NFS III opens "nul" when its Player Car screen comes up; a missing file aborted the game. */
    const char *base = name;
    for (const char *q = name; *q; q++) if (*q == '\\' || *q == '/' || *q == ':') base = q + 1;
    int nul = !strncasecmp(base, "nul", 3) && (base[3] == 0 || base[3] == '.');
    if (nul)
        snprintf(path, sizeof path, "/dev/null");
    else
        win32_host_path(name, path, sizeof path);
    int wr = (acc & 0x40000000u) != 0, rd = (acc & 0x80000000u) != 0 || !wr;
    int fl = wr && rd ? O_RDWR : wr ? O_WRONLY : O_RDONLY;
    switch (disp) {                    /* CREATE_NEW 1, CREATE_ALWAYS 2, OPEN_EXISTING 3, OPEN_ALWAYS 4, TRUNCATE 5 */
    case 1: fl |= O_CREAT | O_EXCL; break;
    case 2: fl |= O_CREAT | O_TRUNC; break;
    case 4: fl |= O_CREAT; break;
    case 5: fl |= O_TRUNC; break;
    }
    if (wr && !nul && win32_cd_path(name)) {   /* a folder that is on the CD: read-only, as there */
        TRACE("CreateFileA \"%s\" acc %x disp %u -> read-only (on the CD)", name, acc, disp);
        win32_set_last_error(ERROR_ACCESS_DENIED);
        RET(c, 7, INVALID_HANDLE);
        return;
    }
    if (nul) {
        fl &= ~(O_CREAT | O_EXCL | O_TRUNC);
    } else if (wr && win32_save_dir[0] && strncmp(path, win32_save_dir, strlen(win32_save_dir))) {
        /* writing a file of the game folder: write a copy in the save folder instead (the original stays) */
        char rel[1024], dst[1024];
        const char *g = name;
        if (g[0] && g[1] == ':') g += 2;
        snprintf(rel, sizeof rel, "%s", g);
        for (char *q = rel; *q; q++) if (*q == '\\') *q = '/';
        snprintf(dst, sizeof dst, "%s/%s", win32_save_dir, rel[0] == '/' ? rel + 1 : rel);
        /* the game folder's subfolders (GameData\TmpTrk...) exist only there: make them in the save folder */
        for (char *q = dst + strlen(win32_save_dir) + 1; (q = strchr(q, '/')); q++) { *q = 0; mkdir(dst, 0755); *q = '/'; }
        if (!(fl & O_TRUNC) && access(path, F_OK) == 0 && access(dst, F_OK) != 0) {
            FILE *in = fopen(path, "rb"), *out = fopen(dst, "wb");
            if (in && out) { char b[65536]; size_t r; while ((r = fread(b, 1, sizeof b, in))) fwrite(b, 1, r, out); }
            if (in) fclose(in);
            if (out) fclose(out);
        }
        snprintf(path, sizeof path, "%s", dst);
    } else if (wr && win32_save_dir[0] && (fl & O_CREAT)) {
        /* a new file in the save folder: its folders (the game folder's, FeData\Config...) may not be there yet */
        size_t n = strlen(win32_save_dir);
        for (char *q = path + n + 1; (q = strchr(q, '/')); q++) { *q = 0; mkdir(path, 0755); *q = '/'; }
    }
    int fd = open(path, fl, 0644);
    TRACE("CreateFileA \"%s\" acc %x disp %u -> %s fd %d", name, acc, disp, path, fd);
    if (fd < 0) {
        win32_set_last_error(errno == ENOENT ? ERROR_FILE_NOT_FOUND : errno == EEXIST ? 80 : ERROR_ACCESS_DENIED);
        RET(c, 7, INVALID_HANDLE);
        return;
    }
    RET(c, 7, handle_new(H_FILE, (void *)(intptr_t)fd));
}

static void ReadFile(X86 *c) {
    uint32_t h = ARG(0), buf = ARG(1), n = ARG(2), pread_ = ARG(3);
    int fd = fd_of(h);
    ssize_t r = fd >= 0 ? read(fd, M + buf, n) : -1;
    if (pread_) wr32(pread_, r > 0 ? (uint32_t)r : 0);
    RET(c, 5, r >= 0);
}

static void WriteFile(X86 *c) {
    uint32_t h = ARG(0), buf = ARG(1), n = ARG(2), pw = ARG(3);
    Handle *p = handle_get(h, 0);
    ssize_t r = -1;
    if (p && p->type == H_STD) { fwrite(M + buf, 1, n, stderr); r = n; }
    else if (p && p->type == H_FILE) r = write((int)(intptr_t)p->obj, M + buf, n);
    if (pw) wr32(pw, r > 0 ? (uint32_t)r : 0);
    RET(c, 5, r >= 0);
}

static void SetFilePointer(X86 *c) {
    uint32_t h = ARG(0), phigh = ARG(2), method = ARG(3);
    int64_t dist = (int32_t)ARG(1);
    if (phigh) dist = (int64_t)(((uint64_t)rd32(phigh) << 32) | ARG(1));
    int fd = fd_of(h);
    off_t r = fd >= 0 ? lseek(fd, dist, method == 0 ? SEEK_SET : method == 1 ? SEEK_CUR : SEEK_END) : -1;
    if (r < 0) { win32_set_last_error(ERROR_INVALID_HANDLE); RET(c, 4, 0xffffffffu); return; }
    if (phigh) wr32(phigh, (uint32_t)((uint64_t)r >> 32));
    RET(c, 4, (uint32_t)r);
}

static void GetFileSize(X86 *c) {
    struct stat st;
    int fd = fd_of(ARG(0));
    if (fd < 0 || fstat(fd, &st)) { RET(c, 2, 0xffffffffu); return; }
    if (ARG(1)) wr32(ARG(1), (uint32_t)((uint64_t)st.st_size >> 32));
    RET(c, 2, (uint32_t)st.st_size);
}

static void GetFileType(X86 *c) {
    Handle *p = handle_get(ARG(0), 0);
    RET(c, 1, !p ? 0 : p->type == H_STD ? 2 : 1);
}

static uint32_t attrs_of(const char *path) {
    struct stat st;
    if (stat(path, &st)) return 0xffffffffu;
    uint32_t a = S_ISDIR(st.st_mode) ? 0x10 : 0x20;
    if (win32_save_dir[0] && strncmp(path, win32_save_dir, strlen(win32_save_dir)) && !S_ISDIR(st.st_mode))
        a = 0x01;                      /* files of the game folder are the CD's: read-only */
    return a;
}

static void GetFileAttributesA(X86 *c) {
    char path[1024];
    win32_host_path(gstr(ARG(0)), path, sizeof path);
    uint32_t a = attrs_of(path);
    TRACE("GetFileAttributesA \"%s\" -> %x", gstr(ARG(0)), a);
    if (a == 0xffffffffu) win32_set_last_error(ERROR_FILE_NOT_FOUND);
    RET(c, 1, a);
}

static void DeleteFileA(X86 *c) {
    char path[1024];
    win32_host_path(gstr(ARG(0)), path, sizeof path);
    int ok = win32_save_dir[0] && !strncmp(path, win32_save_dir, strlen(win32_save_dir)) && unlink(path) == 0;
    RET(c, 1, ok);
}

/* a folder of the game: made (and removed) only in the save folder, where written files go */
static void save_folder_path(const char *name, char *dst, size_t n) {
    const char *g = name;
    if (g[0] && g[1] == ':') g += 2;
    while (*g == '\\' || *g == '/' || (g[0] == '.' && (g[1] == '\\' || g[1] == '/'))) g += g[0] == '.' ? 2 : 1;
    snprintf(dst, n, "%s/%s", win32_save_dir, g);
    for (char *q = dst; *q; q++) if (*q == '\\') *q = '/';
    for (size_t l = strlen(dst); l > 1 && dst[l - 1] == '/'; l--) dst[l - 1] = 0;   /* "fedata\save\" */
}
static void CreateDirectoryA(X86 *c) {
    char dst[1024], path[1024];
    win32_host_path(gstr(ARG(0)), path, sizeof path);
    save_folder_path(gstr(ARG(0)), dst, sizeof dst);
    struct stat st;
    int exists = stat(path, &st) == 0 && S_ISDIR(st.st_mode);
    for (char *q = dst + strlen(win32_save_dir) + 1; (q = strchr(q, '/')); q++) { *q = 0; mkdir(dst, 0755); *q = '/'; }
    int ok = mkdir(dst, 0755) == 0 && !exists;
    TRACE("CreateDirectoryA \"%s\" -> %s %d", gstr(ARG(0)), dst, ok);
    if (!ok) win32_set_last_error(ERROR_ALREADY_EXISTS);
    RET(c, 2, ok);
}
static void RemoveDirectoryA(X86 *c) {
    char dst[1024];
    save_folder_path(gstr(ARG(0)), dst, sizeof dst);
    RET(c, 1, rmdir(dst) == 0);
}
/* FILETIME: 100 ns units since 1601 */
static void put_filetime(uint32_t a, time_t t) {
    if (!a) return;
    uint64_t v = ((uint64_t)t + 11644473600ull) * 10000000ull;
    wr32(a, (uint32_t)v); wr32(a + 4, (uint32_t)(v >> 32));
}
static void GetFileTime(X86 *c) {
    struct stat st;
    int fd = fd_of(ARG(0)), ok = fd >= 0 && fstat(fd, &st) == 0;
    if (ok) { put_filetime(ARG(1), st.st_ctime); put_filetime(ARG(2), st.st_atime); put_filetime(ARG(3), st.st_mtime); }
    RET(c, 4, ok);
}
static void CompareFileTime(X86 *c) {
    uint64_t a = rd32(ARG(0)) | (uint64_t)rd32(ARG(0) + 4) << 32, b = rd32(ARG(1)) | (uint64_t)rd32(ARG(1) + 4) << 32;
    RET(c, 2, a < b ? 0xffffffffu : a > b);
}
/* _lopen (16-bit compatible): read 0, write 1, read/write 2 in the low bits */
static void _lopen(X86 *c) {
    char path[1024];
    win32_host_path(gstr(ARG(0)), path, sizeof path);
    int fd = (ARG(1) & 3) ? -1 : open(path, O_RDONLY);
    TRACE("_lopen \"%s\" %x -> %d", gstr(ARG(0)), ARG(1), fd);
    RET(c, 2, fd < 0 ? 0xffffffffu : handle_new(H_FILE, (void *)(intptr_t)fd));
}
static void _lclose(X86 *c) {
    int fd = fd_of(ARG(0));
    if (fd >= 0) { close(fd); handle_close(ARG(0)); }
    RET(c, 1, fd >= 0 ? 0 : 0xffffffffu);
}

/* A folder the game has written into lives in the save folder and in the game folder: the search lists the save
 * folder's files, then the game folder's that the save folder does not have (NFS Porsche Unleashed writes a track's
 * .map file, then looks for the track's *.crp files in the same folder). */
typedef struct { DIR *d; char dir[1024]; char pat[256]; char twin[1024]; char first[1024]; } Find;
int win32_game_twin(const char *dir, char *out, size_t n);   /* core.c */
int win32_ci_exists(const char *dir, const char *name);

static int find_next(Find *f, uint32_t data) {
    struct dirent *de;
    for (;;) {
        de = f->d ? readdir(f->d) : NULL;
        if (!de && f->twin[0]) {                 /* the save folder is done: on to the game folder's own */
            if (f->d) closedir(f->d);
            snprintf(f->first, sizeof f->first, "%s", f->dir);
            snprintf(f->dir, sizeof f->dir, "%s", f->twin);
            f->twin[0] = 0;
            f->d = opendir(f->dir);
            continue;
        }
        if (!de) break;
        if (fnmatch(f->pat, de->d_name, FNM_CASEFOLD)) continue;
        if (f->first[0] && win32_ci_exists(f->first, de->d_name)) continue;   /* listed from the save folder */
        char full[2048];
        snprintf(full, sizeof full, "%s/%s", f->dir, de->d_name);
        struct stat st;
        if (stat(full, &st)) continue;
        memset(M + data, 0, 318);
        wr32(data + 0, S_ISDIR(st.st_mode) ? 0x10 : 0x20);
        wr32(data + 32, (uint32_t)st.st_size);
        char up[260];
        snprintf(up, sizeof up, "%s", de->d_name);
        for (char *q = up; *q; q++) *q = (char)toupper((unsigned char)*q);   /* DOS-era names: upper case */
        memcpy(M + data + 44, up, strlen(up) + 1);
        memcpy(M + data + 304, up, strlen(up) < 13 ? strlen(up) + 1 : 13);
        return 1;
    }
    return 0;
}

static void FindFirstFileA(X86 *c) {
    const char *spec = gstr(ARG(0));
    char g[1024];
    snprintf(g, sizeof g, "%s", spec);
    char *bs = strrchr(g, '\\'), *fs = strrchr(g, '/');
    char *sep = bs > fs ? bs : fs;
    Find *f = calloc(1, sizeof *f);
    int cd = (g[0] == 'D' || g[0] == 'd') && g[1] == ':';    /* D: is the CD: the imported disc (the game folder) only */
    if (!sep && g[0] && g[1] == ':') {                       /* "X:name": the drive's current directory, its root here */
        snprintf(f->pat, sizeof f->pat, "%s", g + 2);
        snprintf(f->dir, sizeof f->dir, "%s", win32_game_dir);
        if (!cd) win32_host_path("\\", f->dir, sizeof f->dir);
    } else if (sep && cd && (sep == g + 2 || !strchr(g + 3, '\\'))) {
        snprintf(f->pat, sizeof f->pat, "%s", sep + 1);
        *sep = 0;
        snprintf(f->dir, sizeof f->dir, "%s", win32_game_dir);
        if (sep != g + 2) win32_host_path(g, f->dir, sizeof f->dir);     /* "D:\\folder\\pattern" */
    } else if (sep) {
        snprintf(f->pat, sizeof f->pat, "%s", sep + 1);
        *sep = 0;
        win32_host_path(g[0] ? g : "\\", f->dir, sizeof f->dir);
    } else {
        snprintf(f->pat, sizeof f->pat, "%s", g);
        win32_host_path(".", f->dir, sizeof f->dir);
    }
    if (!strcmp(f->pat, "*.*")) strcpy(f->pat, "*");
    if (!win32_game_twin(f->dir, f->twin, sizeof f->twin)) f->twin[0] = 0;
    f->d = opendir(f->dir);
    TRACE("FindFirstFileA \"%s\" dir %s pat %s", spec, f->dir, f->pat);
    if (!find_next(f, ARG(1))) {
        if (f->d) closedir(f->d);
        free(f);
        win32_set_last_error(ERROR_FILE_NOT_FOUND);
        RET(c, 2, INVALID_HANDLE);
        return;
    }
    RET(c, 2, handle_new(H_FIND, f));
}

static void FindNextFileA(X86 *c) {
    Handle *p = handle_get(ARG(0), H_FIND);
    int ok = p && find_next(p->obj, ARG(1));
    if (!ok) win32_set_last_error(ERROR_NO_MORE_FILES);
    RET(c, 2, ok);
}

static void FindClose(X86 *c) {
    Handle *p = handle_get(ARG(0), H_FIND);
    if (p) { Find *f = p->obj; if (f->d) closedir(f->d); free(f); handle_close(ARG(0)); }
    RET(c, 1, p != NULL);
}

static void GetDriveTypeA(X86 *c) {
    const char *r = gstr(ARG(0));
    char d = r ? (char)toupper((unsigned char)r[0]) : 'C';
    uint32_t t = d == 'C' ? 3 : d == 'D' ? 5 : 1;   /* C: fixed, D: the CD (the imported disc), others: none */
    TRACE("GetDriveTypeA \"%s\" -> %u", r ? r : "(null)", t);
    RET(c, 1, t);
}

static void GetDiskFreeSpaceA(X86 *c) {
    if (ARG(1)) wr32(ARG(1), 64);
    if (ARG(2)) wr32(ARG(2), 512);
    if (ARG(3)) wr32(ARG(3), 60000);
    if (ARG(4)) wr32(ARG(4), 65535);
    RET(c, 5, 1);
}

static void GetCurrentDirectoryA(X86 *c) {
    char d[600];
    snprintf(d, sizeof d, "C:\\%s", win32_get_cwd());
    for (char *q = d; *q; q++) if (*q == '/') *q = '\\';
    size_t n = strlen(d);
    if (ARG(0) > n) memcpy(M + ARG(1), d, n + 1);
    RET(c, 2, (uint32_t)n);
}

static void SetCurrentDirectoryA(X86 *c) {
    TRACE("SetCurrentDirectoryA \"%s\"", gstr(ARG(0)));
    win32_set_cwd(gstr(ARG(0)));
    RET(c, 1, 1);
}

/* ---- process, modules */
static uint32_t cmdline, envstrings;
static char cmdline_text[512] = "NFS_WIN.EXE";
void win32_set_command_line(const char *s) { snprintf(cmdline_text, sizeof cmdline_text, "%s", s); }

static void GetCommandLineA(X86 *c) {
    if (!cmdline) cmdline = gstrdup(cmdline_text);
    RET(c, 0, cmdline);
}

static void GetEnvironmentStrings(X86 *c) {
    if (!envstrings) {
        static const char env[] = "PATH=C:\\WINDOWS\0COMSPEC=C:\\COMMAND.COM\0TEMP=C:\\TEMP\0";
        envstrings = x86_alloc(sizeof env + 1, 16);
        memcpy(M + envstrings, env, sizeof env);
    }
    RET(c, 0, envstrings);
}

uint32_t win32_image_base = 0x400000;
static void GetModuleHandleA(X86 *c) {
    const char *n = gstr(ARG(0));
    TRACE("GetModuleHandleA \"%s\"", n ? n : "(null)");
    RET(c, 1, n ? 0x10000000u : win32_image_base);
}

static void GetModuleFileNameA(X86 *c) {
    char name[600];
    snprintf(name, sizeof name, "C:\\NFS\\%s", cmdline_text);   /* the executable (its folder: see win32_host_path) */
    uint32_t n = ARG(2) < strlen(name) + 1 ? ARG(2) : (uint32_t)strlen(name) + 1;
    memcpy(M + ARG(1), name, n);
    if (n) wr8(ARG(1) + n - 1, 0);
    RET(c, 3, n ? n - 1 : 0);
}

static void GetVersion(X86 *c) { RET(c, 0, 0xc3b60004u); }   /* Windows 95 (build 950) */

#define MAX_LIBS 32
static char lib_names[MAX_LIBS][64];
static unsigned nlibs;
static void LoadLibraryA(X86 *c) {
    const char *n = gstr(ARG(0));
    /* by file name: a DLL loaded by its full path ("c:\\nfs\\glide3x.dll", NFS4's Modern Patch) is the same DLL */
    const char *base = strrchr(n, '\\');
    if (base) base++; else base = n;
    if (strrchr(base, '/')) base = strrchr(base, '/') + 1;
    char low[64];
    snprintf(low, sizeof low, "%s", base);
    for (char *q = low; *q; q++) *q = (char)tolower((unsigned char)*q);
    if (!strchr(low, '.')) strncat(low, ".dll", sizeof low - strlen(low) - 1);
    uint32_t mod = win32_module_handle(low);
    if (mod) { TRACE("LoadLibraryA \"%s\" -> lifted module %08x", n, mod); win32_module_attach(c, mod); RET(c, 1, mod); return; }
    for (unsigned k = 0; k < nlibs; k++)
        if (!strcmp(lib_names[k], low)) { RET(c, 1, 0x10000000u + 0x10000u * (k + 1)); return; }
    if (nlibs == MAX_LIBS) { RET(c, 1, 0); return; }
    snprintf(lib_names[nlibs], 64, "%s", low);
    TRACE("LoadLibraryA \"%s\"", n);
    RET(c, 1, 0x10000000u + 0x10000u * (++nlibs));
}

static void GetProcAddress(X86 *c) {
    uint32_t h = ARG(0), name = ARG(1);
    uint32_t mp = win32_module_proc(h, name);
    if (mp) { TRACE("GetProcAddress %s -> %08x", name < 0x10000 ? "#" : gstr(name), mp); RET(c, 2, mp); return; }
    unsigned k = (h - 0x10000000u) / 0x10000u;
    char full[200];
    const char *dll = k >= 1 && k <= nlibs ? lib_names[k - 1] : "kernel32.dll";
    if (name < 0x10000) snprintf(full, sizeof full, "%s!#%u", dll, name);
    else snprintf(full, sizeof full, "%s!%s", dll, gstr(name));
    TRACE("GetProcAddress %s", full);
    /* GetModuleHandleA answers every named DLL with kernel32's handle: a name kernel32 lacks is looked up in the other
     * DLLs (VEG's NFS III renderer takes DirectDrawCreate from GetModuleHandleA("DDRAW.DLL")) */
    if (name >= 0x10000 && h == 0x10000000u && !win32_import_implemented(full)) {
        uint32_t t = win32_import_any_dll(gstr(name));
        if (t) { RET(c, 2, t); return; }
    }
    RET(c, 2, win32_import(full));
}

/* ---- console and debug */
static void GetStdHandle(X86 *c) {
    static uint32_t std_h[3];
    uint32_t k = (uint32_t)(-(int32_t)ARG(0) - 10);
    if (k > 2) { RET(c, 1, INVALID_HANDLE); return; }
    if (!std_h[k]) std_h[k] = handle_new(H_STD, (void *)(intptr_t)k);
    RET(c, 1, std_h[k]);
}
static void SetStdHandle(X86 *c) { RET(c, 2, 1); }
static void GetConsoleMode(X86 *c) { RET(c, 2, 0); }
static void SetConsoleMode(X86 *c) { RET(c, 2, 0); }
static void ReadConsoleInputA(X86 *c) { if (ARG(3)) wr32(ARG(3), 0); RET(c, 4, 0); }
static void WriteConsoleA(X86 *c) {
    fwrite(M + ARG(1), 1, ARG(2), stderr);
    if (ARG(3)) wr32(ARG(3), ARG(2));
    RET(c, 5, 1);
}
static void OutputDebugStringA(X86 *c) { x86_log("[debug] %s", gstr(ARG(0))); RET(c, 1, 0); }
static void DebugBreak(X86 *c) { x86_log("[kernel32] DebugBreak from %08x\n", rd32(c->r[ESP])); RET(c, 0, 0); }
static void GetLastError(X86 *c) { RET(c, 0, win32_get_last_error()); }

/* ---- serial ports: none */
static void comm_fail1(X86 *c) { RET(c, 1, 0); }
static void comm_fail2(X86 *c) { RET(c, 2, 0); }
static void GetOverlappedResult(X86 *c) { RET(c, 4, 0); }

static const Win32Export exports[] = {
    {"kernel32.dll!CloseHandle", CloseHandle}, {"kernel32.dll!CreateEventA", CreateEventA},
    {"kernel32.dll!CreateFileA", CreateFileA}, {"kernel32.dll!CreateMutexA", CreateMutexA},
    {"kernel32.dll!CreateThread", CreateThread}, {"kernel32.dll!DebugBreak", DebugBreak},
    {"kernel32.dll!DuplicateHandle", DuplicateHandle}, {"kernel32.dll!EscapeCommFunction", comm_fail2},
    {"kernel32.dll!ExitProcess", ExitProcess}, {"kernel32.dll!ExitThread", ExitThread},
    {"kernel32.dll!FindClose", FindClose}, {"kernel32.dll!FindFirstFileA", FindFirstFileA},
    {"kernel32.dll!FindNextFileA", FindNextFileA}, {"kernel32.dll!GetCommModemStatus", comm_fail2},
    {"kernel32.dll!GetCommState", comm_fail2}, {"kernel32.dll!GetCurrentDirectoryA", GetCurrentDirectoryA},
    {"kernel32.dll!GetCurrentProcess", GetCurrentProcess}, {"kernel32.dll!GetCurrentThreadId", GetCurrentThreadId},
    {"kernel32.dll!GetCurrentThread", GetCurrentThread}, {"kernel32.dll!GetDiskFreeSpaceA", GetDiskFreeSpaceA},
    {"kernel32.dll!GetDriveTypeA", GetDriveTypeA}, {"kernel32.dll!GetFileAttributesA", GetFileAttributesA},
    {"kernel32.dll!GetFileSize", GetFileSize}, {"kernel32.dll!GetLastError", GetLastError},
    {"kernel32.dll!GetModuleHandleA", GetModuleHandleA}, {"kernel32.dll!GetOverlappedResult", GetOverlappedResult},
    {"kernel32.dll!GetThreadPriority", GetThreadPriority}, {"kernel32.dll!GetTickCount", GetTickCount},
    {"kernel32.dll!GlobalAlloc", GlobalAlloc}, {"kernel32.dll!GlobalFree", GlobalFree},
    {"kernel32.dll!GlobalLock", GlobalLock}, {"kernel32.dll!GlobalMemoryStatus", GlobalMemoryStatus},
    {"kernel32.dll!GlobalUnlock", GlobalUnlock}, {"kernel32.dll!OutputDebugStringA", OutputDebugStringA},
    {"kernel32.dll!PurgeComm", comm_fail2}, {"kernel32.dll!ReadFile", ReadFile},
    {"kernel32.dll!ReleaseMutex", ReleaseMutex}, {"kernel32.dll!ResumeThread", ResumeThread},
    {"kernel32.dll!SetCommState", comm_fail2}, {"kernel32.dll!SetCommTimeouts", comm_fail2},
    {"kernel32.dll!SetCurrentDirectoryA", SetCurrentDirectoryA}, {"kernel32.dll!SetEvent", SetEvent},
    {"kernel32.dll!ResetEvent", ResetEvent}, {"kernel32.dll!PulseEvent", PulseEvent},
    {"kernel32.dll!CreateDirectoryA", CreateDirectoryA}, {"kernel32.dll!RemoveDirectoryA", RemoveDirectoryA},
    {"kernel32.dll!GetFileTime", GetFileTime}, {"kernel32.dll!CompareFileTime", CompareFileTime},
    {"kernel32.dll!_lopen", _lopen}, {"kernel32.dll!_lclose", _lclose},
    {"kernel32.dll!SetFilePointer", SetFilePointer}, {"kernel32.dll!SetPriorityClass", SetPriorityClass},
    {"kernel32.dll!SetThreadPriority", SetThreadPriority}, {"kernel32.dll!SleepEx", SleepEx},
    {"kernel32.dll!Sleep", Sleep}, {"kernel32.dll!TerminateThread", TerminateThread},
    {"kernel32.dll!WaitForMultipleObjectsEx", WaitForMultipleObjectsEx}, {"kernel32.dll!WriteFile", WriteFile},
    {"kernel32.dll!DeleteFileA", DeleteFileA}, {"kernel32.dll!GetCommandLineA", GetCommandLineA},
    {"kernel32.dll!GetConsoleMode", GetConsoleMode}, {"kernel32.dll!GetCurrentProcessId", GetCurrentProcessId},
    {"kernel32.dll!GetEnvironmentStrings", GetEnvironmentStrings}, {"kernel32.dll!GetFileType", GetFileType},
    {"kernel32.dll!GetLocalTime", GetLocalTime}, {"kernel32.dll!GetModuleFileNameA", GetModuleFileNameA},
    {"kernel32.dll!GetProcAddress", GetProcAddress}, {"kernel32.dll!GetStdHandle", GetStdHandle},
    {"kernel32.dll!GetTimeZoneInformation", GetTimeZoneInformation}, {"kernel32.dll!GetVersion", GetVersion},
    {"kernel32.dll!LoadLibraryA", LoadLibraryA}, {"kernel32.dll!LocalAlloc", LocalAlloc},
    {"kernel32.dll!LocalFree", LocalFree}, {"kernel32.dll!ReadConsoleInputA", ReadConsoleInputA},
    {"kernel32.dll!SetConsoleMode", SetConsoleMode}, {"kernel32.dll!SetStdHandle", SetStdHandle},
    {"kernel32.dll!TlsAlloc", TlsAlloc}, {"kernel32.dll!TlsFree", TlsFree},
    {"kernel32.dll!TlsGetValue", TlsGetValue}, {"kernel32.dll!TlsSetValue", TlsSetValue},
    {"kernel32.dll!CreateSemaphoreA", CreateSemaphoreA}, {"kernel32.dll!ReleaseSemaphore", ReleaseSemaphore},
    {"kernel32.dll!WaitForSingleObject", WaitForSingleObject}, {"kernel32.dll!WriteConsoleA", WriteConsoleA},
    {0, 0}};

uint32_t win32_main_tib(uint32_t stack_top) { return make_tib(stack_top, X86_STACK_SIZE, 0x0fff); }

void win32_init_kernel32(void) {
    (void)comm_fail1;
    x86_poll_hook = poll_hook;
    win32_register(exports);
}
