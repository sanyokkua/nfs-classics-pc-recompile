/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * x87 for the lifted code, in double precision (Apple Silicon has no 80-bit type). The games' race code is integer;
 * x87 appears in the C runtime (printf, timing) only: a 64-bit mantissa is not needed there (verify per game). */
#pragma once
#include <math.h>
#include "x86.h"

#define ST(i) c->st[(c->top + (i)) & 7]
static inline void fpush(X86 *c, double v) { c->top = (c->top - 1) & 7; ST(0) = v; }
static inline double fpop(X86 *c) { double v = ST(0); c->top = (c->top + 1) & 7; return v; }

static inline float rdf32(uint32_t a) { float f; uint32_t v = rd32(a); memcpy(&f, &v, 4); return f; }
static inline double rdf64(uint32_t a) { double d; memcpy(&d, M + a, 8); return d; }
static inline void wrf32(uint32_t a, double d) { float f = (float)d; uint32_t v; memcpy(&v, &f, 4); wr32(a, v); }
static inline void wrf64(uint32_t a, double d) { memcpy(M + a, &d, 8); }
static inline double rdf80(uint32_t a) {
    uint64_t m; memcpy(&m, M + a, 8); uint16_t se = rd16(a + 8);
    if (!m && !(se & 0x7fff)) return (se & 0x8000) ? -0.0 : 0.0;
    double v = ldexp((double)m, (int)(se & 0x7fff) - 16383 - 63); return (se & 0x8000) ? -v : v; }
static inline void wrf80(uint32_t a, double d) {
    uint16_t se = signbit(d) ? 0x8000 : 0; d = fabs(d); uint64_t m = 0;
    if (d != 0) { int e; double f = frexp(d, &e); m = (uint64_t)ldexp(f, 64); se |= (uint16_t)(e - 1 + 16383); }
    memcpy(M + a, &m, 8); wr16(a + 8, se); }
static inline int64_t fround(X86 *c, double v) {
    switch (c->fcw >> 10 & 3) { case 0: return (int64_t)nearbyint(v); case 1: return (int64_t)floor(v);
    case 2: return (int64_t)ceil(v); default: return (int64_t)trunc(v); } }
static inline double frint(X86 *c, double v) {
    switch (c->fcw >> 10 & 3) { case 0: return nearbyint(v); case 1: return floor(v); case 2: return ceil(v);
    default: return trunc(v); } }
/* whether v is a number within about +-2^(n-1), safe to round to int64 (fist then range-checks the rounded value) */
static inline int fint_ok(double v, int n) {
    double lim = ldexp(1.0, n - 1);
    return v == v && v > -lim - 1.0 && v < lim; }
/* compare: C0 (bit 8) less, C2 (bit 10) unordered, C3 (bit 14) equal */
static inline void fcmp(X86 *c, double a, double b) {
    c->fsw &= ~0x4500;
    if (isnan(a) || isnan(b)) c->fsw |= 0x4500; else if (a < b) c->fsw |= 0x100; else if (a == b) c->fsw |= 0x4000; }
/* fxam: the class of ST(0) in C3 C2 C0 and its sign in C1 (no tag word: a register is never reported empty) */
static inline void fxam(X86 *c) {
    double v = ST(0);
    c->fsw &= ~0x4700;
    if (signbit(v)) c->fsw |= 0x200;
    switch (fpclassify(v)) {
    case FP_NAN: c->fsw |= 0x100; break;
    case FP_INFINITE: c->fsw |= 0x500; break;
    case FP_ZERO: c->fsw |= 0x4000; break;
    case FP_SUBNORMAL: c->fsw |= 0x4400; break;
    default: c->fsw |= 0x400; break;
    } }
static inline uint16_t fstsw(X86 *c) { return (uint16_t)((c->fsw & ~0x3800) | (c->top & 7) << 11); }
static inline void finit(X86 *c) { c->fcw = 0x37f; c->fsw = 0; c->top = 0; }
