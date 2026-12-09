/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "x86_rt.h"
#include <stdatomic.h>

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

uint8_t *M;
__thread uint32_t x86_fs_base, x86_gs_base;

/* ---- memory: guest addresses 0x20000000.. belong to the runtime (heaps, stacks, objects) */
#define RT_LO 0x20000000u
#define RT_HI 0xe0000000u
static pthread_mutex_t mem_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t rt_top = RT_LO;
/* blocks: a small sorted table; freed blocks are reused first-fit by size */
typedef struct { uint32_t addr, size; uint8_t used; } Block;
static Block *blocks;
static unsigned nblocks, capblocks;

/* NFSPC_WATCH="addr,addr,...[@ms]" (test aid): the 32-bit words at those guest addresses, logged when they change
 * (polled every ms, default 100) */
static void *watch_thread(void *arg) {
    const char *spec = arg;
    uint32_t a[32], last[32];
    int n = 0, ms = 100;
    for (const char *p = spec; *p && n < 32;) {
        a[n] = (uint32_t)strtoul(p, (char **)&p, 16);
        last[n] = ~rd32(a[n]);
        n++;
        if (*p == ',') p++;
        else if (*p == '@') { ms = atoi(p + 1); break; }
        else break;
    }
    for (;;) {
        for (int k = 0; k < n; k++) {
            uint32_t v = rd32(a[k]);
            if (v != last[k]) { x86_log("[watch] %08x = %08x\n", a[k], v); last[k] = v; }
        }
        usleep((useconds_t)ms * 1000);
    }
    return NULL;
}

void x86_mem_init(void) {
    M = mmap(NULL, (1ull << 32) + 65536, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    if (M == MAP_FAILED) x86_fatal("cannot reserve the 4 GB guest address space");
    if (getenv("NFSPC_WATCH")) {
        pthread_t t;
        pthread_create(&t, NULL, watch_thread, (void *)getenv("NFSPC_WATCH"));
        pthread_detach(t);
    }
}

uint32_t x86_alloc(uint32_t size, uint32_t align) {
    if (align < 16) align = 16;
    size = (size + 15) & ~15u;
    if (!size) size = 16;
    pthread_mutex_lock(&mem_lock);
    for (unsigned k = 0; k < nblocks; k++) {
        Block *b = &blocks[k];
        if (!b->used && b->size >= size && !(b->addr & (align - 1))) {
            if (b->size >= size + 4096) {        /* split */
                if (nblocks == capblocks) {
                    capblocks = capblocks ? capblocks * 2 : 1024;
                    blocks = realloc(blocks, capblocks * sizeof *blocks);
                    b = &blocks[k];
                }
                memmove(&blocks[k + 2], &blocks[k + 1], (nblocks - k - 1) * sizeof *blocks);
                blocks[k + 1] = (Block){ b->addr + size, b->size - size, 0 };
                b->size = size;
                nblocks++;
            }
            b->used = 1;
            memset(M + b->addr, 0, b->size);
            pthread_mutex_unlock(&mem_lock);
            return b->addr;
        }
    }
    uint32_t a = (rt_top + align - 1) & ~(align - 1);
    if ((uint64_t)a + size > RT_HI) { pthread_mutex_unlock(&mem_lock); return 0; }
    if (a != rt_top) {                           /* the alignment gap becomes a free block */
        if (nblocks == capblocks) { capblocks = capblocks ? capblocks * 2 : 1024; blocks = realloc(blocks, capblocks * sizeof *blocks); }
        blocks[nblocks++] = (Block){ rt_top, a - rt_top, 0 };
    }
    if (nblocks == capblocks) { capblocks = capblocks ? capblocks * 2 : 1024; blocks = realloc(blocks, capblocks * sizeof *blocks); }
    blocks[nblocks++] = (Block){ a, size, 1 };
    rt_top = a + size;
    memset(M + a, 0, size);
    pthread_mutex_unlock(&mem_lock);
    return a;
}

static Block *find_block(uint32_t addr) {
    unsigned lo = 0, hi = nblocks;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (blocks[mid].addr < addr) lo = mid + 1; else hi = mid;
    }
    return lo < nblocks && blocks[lo].addr == addr ? &blocks[lo] : NULL;
}

void x86_free(uint32_t addr) {
    pthread_mutex_lock(&mem_lock);
    Block *b = find_block(addr);
    if (b) b->used = 0;
    pthread_mutex_unlock(&mem_lock);
}

uint32_t x86_mem_top(void) {
    pthread_mutex_lock(&mem_lock);
    uint32_t t = rt_top;
    pthread_mutex_unlock(&mem_lock);
    return t;
}

uint32_t x86_alloc_size(uint32_t addr) {
    pthread_mutex_lock(&mem_lock);
    Block *b = find_block(addr);
    uint32_t s = b ? b->size : 0;
    pthread_mutex_unlock(&mem_lock);
    return s;
}

/* ---- thunks: host functions at fake guest addresses 0xf0000000 + 16*k */
#define THUNK_BASE 0xf0000000u
#define MAX_THUNKS 8192
static x86_host_fn thunk_fn[MAX_THUNKS];
static const char *thunk_name[MAX_THUNKS];
static unsigned nthunks;

uint32_t x86_thunk(x86_host_fn fn, const char *name) {
    for (unsigned k = 0; k < nthunks; k++)
        if (thunk_fn[k] == fn && thunk_name[k] == name) return THUNK_BASE + 16 * k;
    if (nthunks == MAX_THUNKS) x86_fatal("too many thunks");
    thunk_fn[nthunks] = fn;
    thunk_name[nthunks] = name;
    return THUNK_BASE + 16 * nthunks++;
}

const char *x86_thunk_name(uint32_t a) {
    if (a < THUNK_BASE || (a - THUNK_BASE) / 16 >= nthunks) return NULL;
    return thunk_name[(a - THUNK_BASE) / 16];
}

/* ---- lookup */
static void missing_fn(X86 *c);
static uint32_t missing_addr;

__thread const char *x86_current_thunk;
int x86_trace_thunks;
static __thread uint32_t trace_target;

/* NFSPC_TRACE_API=2: every host call with its return address, first four stack words and the result */
static void trace_thunk(X86 *c) {
    const char *name = x86_current_thunk;
    uint32_t sp = c->r[ESP], k = (trace_target - THUNK_BASE) / 16;
    x86_log("[call] %s(%08x %08x %08x %08x) from %08x\n", name, rd32(sp + 4), rd32(sp + 8), rd32(sp + 12),
            rd32(sp + 16), rd32(sp));
    static uint32_t watch = 1, last;
    if (watch == 1) { const char *w = getenv("NFSPC_WATCH"); watch = w ? (uint32_t)strtoul(w, NULL, 16) : 0; }
    if (watch && rd32(watch) != last) { x86_log("[watch] %08x: %08x -> %08x before this call\n", watch, last, rd32(watch)); last = rd32(watch); }
    ((x86_fn)thunk_fn[k])(c);
    x86_log("[call] %s -> %08x\n", name, c->r[EAX]);
    if (watch && rd32(watch) != last) { x86_log("[watch] %08x: %08x -> %08x in this call\n", watch, last, rd32(watch)); last = rd32(watch); }
}

static struct { const struct x86_fn_entry *t; unsigned n; } mods[8];
static unsigned nmods;
void x86_add_functions(const struct x86_fn_entry *t, unsigned n) {
    if (nmods == 8) x86_fatal("too many lifted modules");
    mods[nmods].t = t;
    mods[nmods++].n = n;
}

x86_fn x86_lookup(uint32_t a) {
    trace_target = a;
    if (a >= THUNK_BASE && (a - THUNK_BASE) / 16 < nthunks && !((a - THUNK_BASE) & 15)) {
        x86_current_thunk = thunk_name[(a - THUNK_BASE) / 16];
        if (x86_trace_thunks) return trace_thunk;
        return (x86_fn)thunk_fn[(a - THUNK_BASE) / 16];
    }
    unsigned lo = 0, hi = x86_function_count;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (x86_functions[mid].addr < a) lo = mid + 1; else hi = mid;
    }
    if (lo < x86_function_count && x86_functions[lo].addr == a) return x86_functions[lo].fn;
    for (unsigned m = 0; m < nmods; m++) {
        lo = 0; hi = mods[m].n;
        while (lo < hi) {
            unsigned mid = (lo + hi) / 2;
            if (mods[m].t[mid].addr < a) lo = mid + 1; else hi = mid;
        }
        if (lo < mods[m].n && mods[m].t[lo].addr == a) return mods[m].t[lo].fn;
    }
    missing_addr = a;
    return missing_fn;
}

/* the return addresses on the guest stack (words that point into the image's code), for error reports */
uint32_t x86_code_lo = 0x401000, x86_code_hi = 0x4ad000;
void x86_backtrace(X86 *c) {
    uint32_t sp = c->r[ESP];
    int n = 0;
    x86_log("[x86] regs eax %08x ebx %08x ecx %08x edx %08x esi %08x edi %08x ebp %08x esp %08x\n", c->r[EAX],
            c->r[EBX], c->r[ECX], c->r[EDX], c->r[ESI], c->r[EDI], c->r[EBP], sp);
    for (uint32_t k = 0; k < 2048 && n < 24; k++) {
        uint32_t v = rd32(sp + 4 * k);
        if (v >= x86_code_lo && v < x86_code_hi) { x86_log("[x86]   [esp+%03x] %08x\n", 4 * k, v); n++; }
    }
}

static void missing_fn(X86 *c) {
    x86_backtrace(c);
    x86_fatal("no lifted function at %08x (called from %08x): add it as a seed", missing_addr, rd32(c->r[ESP]));
}

void x86_call_indirect(X86 *c, uint32_t a) { x86_lookup(a)(c); }

#define CALLBACK_RET 0xfffffff0u

uint32_t x86_callback(X86 *c, uint32_t addr, int n, const uint32_t *args) {
    uint32_t esp = c->r[ESP];
    for (int k = n - 1; k >= 0; k--) push32(c, args[k]);
    push32(c, CALLBACK_RET);
    x86_lookup(addr)(c);
    c->r[ESP] = esp;
    return c->r[EAX];
}

/* ---- the guest lock: a ticket lock, so a waiting thread gets the CPU at the next poll */
static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t lk_cv = PTHREAD_COND_INITIALIZER;
static unsigned lk_next, lk_serving;
static uint64_t lk_since;               /* when the holder took the lock */
static volatile int callbacks_waiting;  /* interrupt-time callbacks waiting for the lock */
volatile int x86_poll_flag;

static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

void x86_lock(void) {
    pthread_mutex_lock(&lk);
    unsigned t = lk_next++;
    if (t != lk_serving) {
        x86_poll_flag = 1;
        while (t != lk_serving) pthread_cond_wait(&lk_cv, &lk);
    }
    pthread_mutex_unlock(&lk);
    lk_since = now_ns();
}

void x86_unlock(void) {
    pthread_mutex_lock(&lk);
    lk_serving++;
    x86_poll_flag = lk_next != lk_serving;
    pthread_cond_broadcast(&lk_cv);
    pthread_mutex_unlock(&lk);
}

/* > 0 while the lock holder runs an "interrupt-time" callback (waveOut, multimedia timer): on the single-CPU Windows 9x
 * machines these games were written for, such a callback runs to completion before the game thread runs again, and
 * the game's mixers rely on it (channel set-up and mixing share state without locks). */
int x86_atomic_depth;

/* While set (by the lock holder), interrupt-time callbacks do not start: a game layer that puts values into memory for
 * a moment (NFS SE's blended 60 fps pictures) keeps them from the sound mixer. Callbacks already running go on. */
volatile int x86_hold_callbacks;
/* While set (by the lock holder), its polls keep the lock: no other guest thread runs until it waits or sleeps (NFS2's
 * blended 60 fps pictures: its loader threads read structures that hold blended counters). */
volatile int x86_hold_threads;
void x86_lock_for_callback(void) {
    __atomic_add_fetch(&callbacks_waiting, 1, __ATOMIC_SEQ_CST);
    for (;;) {
        while (x86_hold_callbacks) usleep(100);
        x86_lock();
        if (!x86_hold_callbacks) break;
        x86_unlock();
    }
    __atomic_sub_fetch(&callbacks_waiting, 1, __ATOMIC_SEQ_CST);
}
/* The lock holder starts a hold: callbacks already waiting run first (they would otherwise wait through the whole
 * hold and, held again and again, run late by many milliseconds), up to 2 ms. */
void x86_hold_callbacks_begin(void) {
    for (int i = 0; i < 40 && __atomic_load_n(&callbacks_waiting, __ATOMIC_SEQ_CST); i++) {
        x86_unlock();
        usleep(50);
        x86_lock();
    }
    x86_hold_callbacks = 1;
}
void (*x86_poll_hook)(X86 *c);

/* A poll hands the lock over when another thread waits, but an ordinary thread only after it has run for a time
 * slice (1 ms): two busy threads (a game's sound thread mixing in a loop and the game thread) would otherwise swap the
 * lock at every loop back-edge, half a million times a second, and spend their time in the hand-over. A waiting
 * interrupt-time callback (timer, waveOut) is let in at once, as the hardware interrupt it stands for would. */
#define X86_SLICE_NS 1000000ull
void x86_poll(X86 *c) {
    (void)c;
    if (x86_atomic_depth || x86_hold_threads) return;
    if (!__atomic_load_n(&callbacks_waiting, __ATOMIC_RELAXED) && now_ns() - lk_since < X86_SLICE_NS) return;
    static int stats = -1;
    if (stats < 0) stats = getenv("NFSPC_LOCK_STATS") != NULL;
    if (stats) {
        static __thread uint64_t since, waited; static __thread unsigned n;
        struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
        x86_unlock(); x86_lock();
        clock_gettime(CLOCK_MONOTONIC, &b);
        uint64_t ta = (uint64_t)a.tv_sec * 1000000000ull + (uint64_t)a.tv_nsec, tb = (uint64_t)b.tv_sec * 1000000000ull + (uint64_t)b.tv_nsec;
        waited += tb - ta; n++;
        if (!since) since = ta;
        if (tb - since > 2000000000ull) { x86_log("[x86] poll (thread %p): %u hand-overs, %.1f ms waited in %.1f s\n", (void *)pthread_self(), n, waited / 1e6, (tb - since) / 1e9); since = tb; waited = 0; n = 0; }
    } else { x86_unlock(); x86_lock(); }
    if (x86_poll_hook) x86_poll_hook(c);
}

/* every guest stack (contexts are never freed): x86_in_stack tells tools that scan memory (nfs1 60 fps) to leave them */
enum { MAX_STACKS = 256 };
static uint32_t stack_lo[MAX_STACKS];
static _Atomic int nstacks;
int x86_in_stack(uint32_t a) {
    int n = nstacks;
    for (int i = 0; i < n; i++) if (a - stack_lo[i] < X86_STACK_SIZE) return 1;
    return 0;
}

X86 *x86_new_context(void) {
    X86 *c = calloc(1, sizeof *c);
    uint32_t stack = x86_alloc(X86_STACK_SIZE, 4096);
    if (nstacks < MAX_STACKS) { stack_lo[nstacks] = stack; nstacks++; }
    c->r[ESP] = stack + X86_STACK_SIZE - 64;
    c->seg[0] = c->seg[2] = c->seg[3] = 0x23;    /* flat data selectors (values as Windows 95 used) */
    c->seg[1] = 0x1b;
    c->fcw = 0x37f;
    c->iflag = 1;
    return c;
}

/* ---- errors and logs */
void x86_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

_Noreturn void x86_fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "[x86] fatal: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    fflush(stderr);
    abort();
}

void x86_unhandled(X86 *c, uint32_t a, const char *what) {
    x86_backtrace(c);
    x86_fatal("unhandled instruction at %08x: %s (esp %08x)", a, what, c->r[ESP]);
}

void x86_divide_error(X86 *c) { x86_backtrace(c); x86_fatal("divide error (esp %08x)", c->r[ESP]); }
