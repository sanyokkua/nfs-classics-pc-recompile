/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * Runtime services for lifted x86 code: guest memory, the function table, calls into guest code, guest threads.
 *
 * Guest threads run one at a time (a 1990s PC had one CPU and the games were written for that): a fair ticket lock is
 * held while guest code runs; lifted loops poll at back-edges and hand over when another guest thread waits; every
 * blocking OS call releases the lock. */
#pragma once
#include "x86.h"
#include "../pc.h"

#define X86_STACK_SIZE (1u << 20)

void x86_mem_init(void);                       /* reserves the 4 GB guest space at M */
uint32_t x86_alloc(uint32_t size, uint32_t align); /* guest memory from the runtime's own area (zeroed) */
void x86_free(uint32_t addr);
uint32_t x86_alloc_size(uint32_t addr);
uint32_t x86_mem_top(void);                        /* the end of the runtime's guest memory in use (0x20000000..) */

/* Call guest code at addr with n 32-bit stack arguments (pushed right to left), as stdcall or cdecl; returns eax.
 * Uses c's registers and stack; esp is restored afterwards. */
uint32_t x86_callback(X86 *c, uint32_t addr, int n, const uint32_t *args);

/* Host functions callable from guest code: they live at fake guest addresses (thunks) that x86_call_indirect and
 * x86_lookup recognise. The function receives the guest state with the return address on top of the stack. */
typedef void (*x86_host_fn)(X86 *c);
uint32_t x86_thunk(x86_host_fn fn, const char *name);
const char *x86_thunk_name(uint32_t addr);
extern __thread const char *x86_current_thunk;
extern int x86_trace_thunks;                     /* log every host call */   /* the thunk being called (for error messages) */

/* the guest lock */
void x86_lock(void);
void x86_unlock(void);
extern volatile int x86_poll_flag;
void x86_poll(X86 *c);
extern int x86_atomic_depth;
extern volatile int x86_hold_callbacks;  /* set by the lock holder: interrupt-time callbacks wait to start */
extern volatile int x86_hold_threads;   /* set by the lock holder: its polls keep the lock (other threads wait) */
void x86_lock_for_callback(void);        /* x86_lock for an interrupt-time callback (waits while x86_hold_callbacks) */
void x86_hold_callbacks_begin(void);    /* the lock holder sets x86_hold_callbacks after letting waiting callbacks run */
extern void (*x86_poll_hook)(X86 *c);  /* runs after a poll got the lock back (thread termination) */           /* polls do not yield while > 0 (see x86_rt.c) */
#define X86_POLL(c) do { if (__builtin_expect(x86_poll_flag, 0)) x86_poll(c); } while (0)

/* a new guest context with its own stack */
X86 *x86_new_context(void);
int x86_in_stack(uint32_t a);                  /* a is inside a guest stack (any thread's) */

void x86_backtrace(X86 *c);                   /* registers and return addresses on the stack */
extern uint32_t x86_code_lo, x86_code_hi;
void x86_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
_Noreturn void x86_fatal(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
