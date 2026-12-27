/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * Guest CPU state and the inline helpers the lifted code (tools/recomp/x86lift.py) calls: memory, flags, shifts, division.
 * Guest memory is one flat 4 GB reservation: guest address a lives at M + a. */
#pragma once
#include <stdint.h>
#include <string.h>

typedef struct X86 {
    uint32_t r[8];                       /* eax ecx edx ebx esp ebp esi edi */
    uint8_t cf, pf, af, zf, sf, of, df;  /* flags, one byte each */
    uint8_t iflag;                       /* interrupt enable (cli/sti) */
    uint16_t seg[6];                     /* es cs ss ds fs gs selectors (flat model: values only) */
    double st[8];                        /* x87 registers (double precision: see x87.h) */
    uint8_t top;                         /* x87 stack top */
    uint16_t fcw, fsw;                   /* x87 control and status words */
} X86;

enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI };

extern uint8_t *M;

static inline uint8_t  rd8 (uint32_t a) { return M[a]; }
static inline uint16_t rd16(uint32_t a) { uint16_t v; memcpy(&v, M + a, 2); return v; }
static inline uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, M + a, 4); return v; }
static inline void wr8 (uint32_t a, uint8_t v)  { M[a] = v; }
static inline void wr16(uint32_t a, uint16_t v) { memcpy(M + a, &v, 2); }
static inline void wr32(uint32_t a, uint32_t v) { memcpy(M + a, &v, 4); }

static inline void push32(X86 *c, uint32_t v) { c->r[ESP] -= 4; wr32(c->r[ESP], v); }
static inline uint32_t pop32(X86 *c) { uint32_t v = rd32(c->r[ESP]); c->r[ESP] += 4; return v; }
static inline void push16(X86 *c, uint16_t v) { c->r[ESP] -= 2; wr16(c->r[ESP], v); }
static inline uint16_t pop16(X86 *c) { uint16_t v = rd16(c->r[ESP]); c->r[ESP] += 2; return v; }

static inline uint32_t bswap32(uint32_t v) { return __builtin_bswap32(v); }

/* rotate through carry: one bit at a time, as the CPU defines it */
#define X86_RC(N, T)                                                                                          \
static inline T rcl##N(X86 *c, T a, unsigned n) {                                                             \
    n = (n & 31) % (N + 1); for (unsigned k = 0; k < n; k++) { unsigned o = a >> (N - 1) & 1;                 \
    a = (T)(a << 1 | c->cf); c->cf = o; } if (n == 1) c->of = (a >> (N - 1) & 1) ^ c->cf; return a; }        \
static inline T rcr##N(X86 *c, T a, unsigned n) {                                                             \
    n = (n & 31) % (N + 1); if (n == 1) c->of = (a >> (N - 1) & 1) ^ c->cf;                                   \
    for (unsigned k = 0; k < n; k++) { unsigned o = a & 1; a = (T)(a >> 1 | (T)c->cf << (N - 1)); c->cf = o; } \
    return a; }

static inline uint8_t parity8(uint32_t v) { return !__builtin_parity(v & 0xff); }

/* size-generic flag helpers: N = bits (8, 16, 32), MSB, MASK */
#define X86_ARITH(N, T)                                                                                       \
static inline T add##N(X86 *c, T a, T b, unsigned cin) {                                                     \
    uint64_t w = (uint64_t)a + b + cin; T r = (T)w;                                                           \
    c->cf = (w >> N) & 1; c->zf = r == 0; c->sf = r >> (N - 1); c->pf = parity8(r);                           \
    c->af = ((a ^ b ^ r) >> 4) & 1; c->of = (((a ^ r) & (b ^ r)) >> (N - 1)) & 1; return r; }                 \
static inline T sub##N(X86 *c, T a, T b, unsigned bin) {                                                     \
    T r = (T)(a - b - bin);                                                                                   \
    c->cf = bin ? a <= b : a < b; c->zf = r == 0; c->sf = r >> (N - 1); c->pf = parity8(r);                   \
    c->af = ((a ^ b ^ r) >> 4) & 1; c->of = (((a ^ b) & (a ^ r)) >> (N - 1)) & 1; return r; }                 \
static inline T logic##N(X86 *c, T r) {                                                                       \
    c->cf = 0; c->of = 0; c->af = 0; c->zf = r == 0; c->sf = r >> (N - 1); c->pf = parity8(r); return r; }    \
static inline T inc##N(X86 *c, T a) { unsigned cf = c->cf; T r = add##N(c, a, 1, 0); c->cf = cf; return r; } \
static inline T dec##N(X86 *c, T a) { unsigned cf = c->cf; T r = sub##N(c, a, 1, 0); c->cf = cf; return r; } \
static inline T neg##N(X86 *c, T a) { T r = sub##N(c, 0, a, 0); c->cf = a != 0; return r; }                  \
static inline T shl##N(X86 *c, T a, unsigned n) {                                                             \
    n &= 31; if (!n) return a;                                                                                \
    T r = n >= N ? 0 : (T)(a << n); c->cf = n <= N ? (a >> (N - n)) & 1 : 0;                                  \
    c->of = ((r >> (N - 1)) & 1) ^ c->cf; c->zf = r == 0; c->sf = r >> (N - 1); c->pf = parity8(r);           \
    c->af = 0; return r; }                                                                                    \
static inline T shr##N(X86 *c, T a, unsigned n) {                                                             \
    n &= 31; if (!n) return a;                                                                                \
    T r = n >= N ? 0 : (T)(a >> n); c->cf = n <= N ? (a >> (n - 1)) & 1 : 0;                                  \
    c->of = (a >> (N - 1)) & 1; c->zf = r == 0; c->sf = r >> (N - 1); c->pf = parity8(r); c->af = 0;         \
    return r; }                                                                                               \
static inline T sar##N(X86 *c, T a, unsigned n) {                                                             \
    n &= 31; if (!n) return a;                                                                                \
    typedef int##N##_t S; unsigned k = n >= N ? N - 1 : n;                                                    \
    T r = (T)((S)a >> k); if (n >= N) c->cf = (a >> (N - 1)) & 1; else c->cf = ((S)a >> (n - 1)) & 1;        \
    c->of = 0; c->zf = r == 0; c->sf = r >> (N - 1); c->pf = parity8(r); c->af = 0; return r; }              \
static inline T rol##N(X86 *c, T a, unsigned n) {                                                             \
    n &= 31; if (!n) return a; unsigned k = n % N;                                                            \
    T r = k ? (T)((a << k) | (a >> (N - k))) : a; c->cf = r & 1;                                              \
    c->of = ((r >> (N - 1)) & 1) ^ c->cf; return r; }                                                         \
static inline T ror##N(X86 *c, T a, unsigned n) {                                                             \
    n &= 31; if (!n) return a; unsigned k = n % N;                                                            \
    T r = k ? (T)((a >> k) | (a << (N - k))) : a; c->cf = (r >> (N - 1)) & 1;                                 \
    c->of = ((r >> (N - 1)) ^ (r >> (N - 2))) & 1; return r; }

X86_ARITH(8, uint8_t)
X86_ARITH(16, uint16_t)
X86_ARITH(32, uint32_t)
X86_RC(8, uint8_t)
X86_RC(16, uint16_t)
X86_RC(32, uint32_t)

static inline uint32_t shld32(X86 *c, uint32_t a, uint32_t b, unsigned n) {
    n &= 31; if (!n) return a;
    uint32_t r = (a << n) | (b >> (32 - n)); c->cf = (a >> (32 - n)) & 1;
    c->of = ((r ^ a) >> 31) & 1; c->zf = r == 0; c->sf = r >> 31; c->pf = parity8(r); return r; }
static inline uint32_t shrd32(X86 *c, uint32_t a, uint32_t b, unsigned n) {
    n &= 31; if (!n) return a;
    uint32_t r = (a >> n) | (b << (32 - n)); c->cf = (a >> (n - 1)) & 1;
    c->of = ((r ^ a) >> 31) & 1; c->zf = r == 0; c->sf = r >> 31; c->pf = parity8(r); return r; }

/* one-operand multiply/divide (edx:eax), two/three-operand imul */
static inline void mul32(X86 *c, uint32_t b) {
    uint64_t w = (uint64_t)c->r[EAX] * b; c->r[EAX] = (uint32_t)w; c->r[EDX] = (uint32_t)(w >> 32);
    c->cf = c->of = c->r[EDX] != 0; }
static inline void imul1_32(X86 *c, uint32_t b) {
    int64_t w = (int64_t)(int32_t)c->r[EAX] * (int32_t)b; c->r[EAX] = (uint32_t)w; c->r[EDX] = (uint32_t)((uint64_t)w >> 32);
    c->cf = c->of = w != (int32_t)w; }
static inline uint32_t imul32(X86 *c, uint32_t a, uint32_t b) {
    int64_t w = (int64_t)(int32_t)a * (int32_t)b; c->cf = c->of = w != (int32_t)w; return (uint32_t)w; }
static inline uint16_t imul16(X86 *c, uint16_t a, uint16_t b) {
    int32_t w = (int32_t)(int16_t)a * (int16_t)b; c->cf = c->of = w != (int16_t)w; return (uint16_t)w; }
void x86_divide_error(X86 *c);
extern __thread uint32_t x86_fs_base, x86_gs_base;     /* fs:/gs: segment bases (Win32: fs = the thread information block) */
static inline void imul1_8(X86 *c, uint8_t b) {
    int16_t w = (int16_t)((int8_t)c->r[EAX] * (int8_t)b); c->r[EAX] = (c->r[EAX] & 0xffff0000u) | (uint16_t)w;
    c->cf = c->of = w != (int8_t)w; }
static inline void imul1_16(X86 *c, uint16_t b) {
    int32_t w = (int16_t)c->r[EAX] * (int16_t)b; c->r[EAX] = (c->r[EAX] & 0xffff0000u) | (uint16_t)w;
    c->r[EDX] = (c->r[EDX] & 0xffff0000u) | (uint16_t)((uint32_t)w >> 16); c->cf = c->of = w != (int16_t)w; }
static inline void mul_8(X86 *c, uint8_t b) {
    uint16_t w = (uint16_t)((uint8_t)c->r[EAX] * b); c->r[EAX] = (c->r[EAX] & 0xffff0000u) | w; c->cf = c->of = w >> 8 != 0; }
static inline void mul_16(X86 *c, uint16_t b) {
    uint32_t w = (uint32_t)(uint16_t)c->r[EAX] * b; c->r[EAX] = (c->r[EAX] & 0xffff0000u) | (uint16_t)w;
    c->r[EDX] = (c->r[EDX] & 0xffff0000u) | (uint16_t)(w >> 16); c->cf = c->of = (w >> 16) != 0; }
static inline void div_8(X86 *c, uint8_t b) {
    uint16_t n = (uint16_t)c->r[EAX]; if (!b || n / b > 0xff) { x86_divide_error(c); return; }
    c->r[EAX] = (c->r[EAX] & 0xffff0000u) | (uint16_t)((n % b) << 8 | (n / b)); }
static inline void div_16(X86 *c, uint16_t b) {
    uint32_t n = (uint32_t)(uint16_t)c->r[EDX] << 16 | (uint16_t)c->r[EAX]; if (!b || n / b > 0xffff) { x86_divide_error(c); return; }
    c->r[EAX] = (c->r[EAX] & 0xffff0000u) | (uint16_t)(n / b); c->r[EDX] = (c->r[EDX] & 0xffff0000u) | (uint16_t)(n % b); }
static inline void idiv_8(X86 *c, uint8_t b) {
    int16_t n = (int16_t)c->r[EAX]; if (!b) { x86_divide_error(c); return; } int q = n / (int8_t)b;
    if (q != (int8_t)q) { x86_divide_error(c); return; }
    c->r[EAX] = (c->r[EAX] & 0xffff0000u) | (uint16_t)((uint8_t)(n % (int8_t)b) << 8 | (uint8_t)q); }
static inline void idiv_16(X86 *c, uint16_t b) {
    int32_t n = (int32_t)((uint32_t)(uint16_t)c->r[EDX] << 16 | (uint16_t)c->r[EAX]); if (!b) { x86_divide_error(c); return; }
    int32_t q = n / (int16_t)b; if (q != (int16_t)q) { x86_divide_error(c); return; }
    c->r[EAX] = (c->r[EAX] & 0xffff0000u) | (uint16_t)q; c->r[EDX] = (c->r[EDX] & 0xffff0000u) | (uint16_t)(n % (int16_t)b); }
static inline void div32(X86 *c, uint32_t b) {
    uint64_t n = ((uint64_t)c->r[EDX] << 32) | c->r[EAX];
    if (!b || n / b > 0xffffffffu) { x86_divide_error(c); return; }
    c->r[EAX] = (uint32_t)(n / b); c->r[EDX] = (uint32_t)(n % b); }
static inline void idiv32(X86 *c, uint32_t b) {
    int64_t n = (int64_t)(((uint64_t)c->r[EDX] << 32) | c->r[EAX]);
    if (!b) { x86_divide_error(c); return; }
    int64_t q = n / (int32_t)b;
    if (q != (int32_t)q) { x86_divide_error(c); return; }
    c->r[EAX] = (uint32_t)q; c->r[EDX] = (uint32_t)(n % (int32_t)b); }

static inline uint32_t x86_get_eflags(X86 *c) {
    return c->cf | 2 | c->pf << 2 | c->af << 4 | c->zf << 6 | c->sf << 7 | c->iflag << 9 | c->df << 10 | c->of << 11; }
static inline void x86_set_eflags(X86 *c, uint32_t f) {
    c->cf = f & 1; c->pf = f >> 2 & 1; c->af = f >> 4 & 1; c->zf = f >> 6 & 1; c->sf = f >> 7 & 1;
    c->iflag = f >> 9 & 1; c->df = f >> 10 & 1; c->of = f >> 11 & 1; }

/* the runtime: indirect calls/jumps, interrupts and ports */
typedef void (*x86_fn)(X86 *);
struct x86_fn_entry { uint32_t addr; x86_fn fn; };
extern const struct x86_fn_entry x86_functions[];  /* sorted by address (generated) */
extern const unsigned x86_function_count;
extern const uint32_t x86_entry;
x86_fn x86_lookup(uint32_t addr);              /* lifted function at addr, or an interpreter fallback */
/* another lifted module's table (a DLL lifted with --table): searched after the executable's */
void x86_add_functions(const struct x86_fn_entry *table, unsigned count);
void x86_call_indirect(X86 *c, uint32_t addr);  /* return address already pushed */
void x86_int(X86 *c, uint8_t n);
uint32_t x86_in(X86 *c, uint16_t port, int size);
void x86_out(X86 *c, uint16_t port, uint32_t v, int size);
void x86_cli(X86 *c);
/* rdtsc (EDX:EAX, a 450 MHz count from the host clock) and cpuid (a Pentium II: FPU, TSC, CX8, CMOV; no MMX) */
void x86_rdtsc(X86 *c);
void x86_cpuid(X86 *c);
void x86_sti(X86 *c);
void x86_unhandled(X86 *c, uint32_t addr, const char *what);
