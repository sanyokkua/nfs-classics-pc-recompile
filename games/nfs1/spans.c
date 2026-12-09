/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS SE (PC): native copies of three of the game's inner loops, the race picture's largest costs once lifted.
 *
 * 0x4a070c, the affine textured span filler:
 *
 * The game's routine draws one row of a textured polygon, 8-bit texels to 8-bit pixels, with the texture step split
 * into a 16-bit fraction in two registers and the carries chosen by `adc` / `sbb`. Lifted, every carry is computed as
 * a flag, which made it the race picture's largest cost (about a third of it at 2x). This copy writes the same bytes:
 *
 *   arguments (cdecl, 9): src, dst, u (low 16 bits), du, v (low 16 bits), dv, step when v carries, step otherwise, n
 *   per pixel: u += du (carry c1); pixel = *src; src += (v carried ? step_c : step_n) + c1; v += dv (carry for next)
 *   v is stepped once before the first pixel. The count argument is left as the game leaves it (-1, or n - 1 when
 *   n <= 0); the caller pops the arguments and reads none of eax, ecx, edx afterwards (0x487732).
 *
 * 0x48cc49, a row copy through a column table (the scaled 2D layers): dst = arg0 + [0x4c78e0], src = arg1 + [0x4c7964],
 *   n = arg2, table = [0x4c7960] (32-bit offsets); dst[i] = src[table[i]] in pixels of 8, 16 or 32 bits by the colour
 *   depth byte [0x4c78cc] (<= 8, <= 16, more). All eight callers pop the 3 arguments and read no scratch register.
 *
 * 0x4a02d8, the same span with a transparent colour (described at span_t).
 *
 * On the GPU path (gpu.c) the rows these write into the big picture are recorded instead.
 *
 * NFSPC_SPAN_CHECK=1 (test): runs the game's routine and the native one on the same call for the first 200000 calls of
 * each and logs any difference. */
#include "../../runtime/win32/win32.h"
#include "nfs1_rows.h"
#include <stdlib.h>
#include <string.h>

void orig_f_004a070c(X86 *c);

static void span(X86 *c) {
    uint32_t sp = c->r[ESP];
    uint32_t src = rd32(sp + 4), dst = rd32(sp + 8);
    uint32_t u = rd32(sp + 12) & 0xffff, du = rd32(sp + 16) & 0xffff;
    uint32_t v = rd32(sp + 20) << 16, dv = rd32(sp + 24) << 16;
    uint32_t step_c = rd32(sp + 28), step_n = rd32(sp + 32);
    int32_t n = (int32_t)rd32(sp + 36);
    uint32_t nv = v + dv;
    int vc = nv < v;
    v = nv;
    static uint8_t row[1 << 16];
    int rec = nfs1_capturing && n > 0 && n <= (int32_t)sizeof row;
    uint8_t *d = rec ? row : M + dst;
    for (int32_t i = 0; i < n; i++) {
        u += du;
        uint32_t c1 = u >> 16;
        u &= 0xffff;
        d[i] = M[src];
        src += (vc ? step_c : step_n) + c1;
        nv = v + dv;
        vc = nv < v;
        v = nv;
    }
    if (rec && !nfs1_gpu_bytes(dst, row, n, 0)) memcpy(M + dst, row, (size_t)n);
    wr32(sp + 36, n > 0 ? 0xffffffffu : (uint32_t)(n - 1));
    c->r[ESP] = sp + 4;
}

/* 0x4a02d8, the same span with a transparent colour (255 is not written; 8-bit pictures only), its own argument layout:
 *   src, dst, a, da, b, db, step when b carries, step otherwise, n
 *   per pixel: b += db (16 bits, carry c1); pixel = *src; a += da (high 16 bits, carry c2);
 *   src += (c1 ? step_c : step_n) + c2; written unless 255. */
void orig_f_004a02d8(X86 *c);
static void span_t(X86 *c) {
    uint32_t sp = c->r[ESP];
    if (rd8(0x4c78cc) == 0x10) { orig_f_004a02d8(c); return; }
    uint32_t src = rd32(sp + 4), dst = rd32(sp + 8);
    uint32_t a = rd32(sp + 12) << 16, da = rd32(sp + 16) << 16;
    uint32_t b = rd32(sp + 20) & 0xffff, db = rd32(sp + 24) & 0xffff;
    uint32_t step_c = rd32(sp + 28), step_n = rd32(sp + 32);
    int32_t n = (int32_t)rd32(sp + 36);
    static uint8_t row[1 << 16];
    int rec = nfs1_capturing && n > 0 && n <= (int32_t)sizeof row;
    uint8_t *d = rec ? row : M + dst;
    if (rec) memset(row, 0xff, (size_t)n);
    for (int32_t i = 0; i < n; i++) {
        b += db;
        uint32_t c1 = b >> 16;
        b &= 0xffff;
        uint8_t px = M[src];
        uint32_t na = a + da, c2 = na < a;
        a = na;
        src += (c1 ? step_c : step_n) + c2;
        if (px != 0xff) d[i] = px;
    }
    if (rec && !nfs1_gpu_bytes(dst, row, n, 1))
        for (int32_t i = 0; i < n; i++) if (row[i] != 0xff) M[dst + (uint32_t)i] = row[i];
    wr32(sp + 36, n > 0 ? 0xffffffffu : (uint32_t)(n - 1));
    c->r[ESP] = sp + 4;
}
void orig_f_0048cc49(X86 *c);

static void gather(X86 *c) {
    uint32_t sp = c->r[ESP];
    uint32_t dst = rd32(sp + 4) + rd32(0x4c78e0), src = rd32(sp + 8) + rd32(0x4c7964), tab = rd32(0x4c7960);
    int32_t n = (int32_t)rd32(sp + 12);
    int8_t depth = (int8_t)rd8(0x4c78cc);
    const uint8_t *t = M + tab;
    if (depth <= 8) {
        static uint8_t row[1 << 16];
        int rec = nfs1_capturing && n > 0 && n <= (int32_t)sizeof row;
        uint8_t *d = rec ? row : M + dst;
        for (int32_t i = 0; i < n; i++) { uint32_t o; memcpy(&o, t + 4 * i, 4); d[i] = M[src + o]; }
        if (rec && !nfs1_gpu_bytes(dst, row, n, 0)) memcpy(M + dst, row, (size_t)n);
    } else if (depth <= 16) {
        for (int32_t i = 0; i < n; i++) { uint32_t o; memcpy(&o, t + 4 * i, 4); memcpy(M + dst + 2u * i, M + src + 2 * o, 2); }
    } else {
        for (int32_t i = 0; i < n; i++) { uint32_t o; memcpy(&o, t + 4 * i, 4); memcpy(M + dst + 4u * i, M + src + 4 * o, 4); }
    }
    c->r[ESP] = sp + 4;
}

static int check = -1, check2 = -1;

/* test: the game's routine, then the native one on the same input; compares the bytes written and the stack */
static void compare(X86 *c, void (*game)(X86 *), void (*native)(X86 *), uint32_t dst, size_t len, int nargs, const char *what) {
    uint32_t sp = c->r[ESP];
    uint32_t regs[8], args[10];
    memcpy(regs, c->r, sizeof regs);
    for (int i = 0; i <= nargs; i++) args[i] = rd32(sp + 4u * i);
    uint8_t *before = malloc(len + 1), *mine = malloc(len + 1);
    memcpy(before, M + dst, len);
    native(c);
    memcpy(mine, M + dst, len);
    uint32_t my_esp = c->r[ESP], my_last = rd32(sp + 4u * nargs);
    memcpy(M + dst, before, len);
    memcpy(c->r, regs, sizeof regs);
    for (int i = 0; i <= nargs; i++) wr32(sp + 4u * i, args[i]);
    game(c);
    if (memcmp(mine, M + dst, len) || my_esp != c->r[ESP] || my_last != rd32(sp + 4u * nargs))
        x86_log("[nfs1] span check: %s differs (dst %08x, %zu bytes)\n", what, dst, len);
    free(before);
    free(mine);
}

void f_0048cc49(X86 *c) {
    if (check2 < 0) check2 = getenv("NFSPC_SPAN_CHECK") ? 200000 : 0;
    if (!check2 || nfs1_capturing) { gather(c); return; }
    if (!--check2) x86_log("[nfs1] span check: row copies done\n");
    uint32_t sp = c->r[ESP];
    int32_t n = (int32_t)rd32(sp + 12);
    int8_t depth = (int8_t)rd8(0x4c78cc);
    compare(c, orig_f_0048cc49, gather, rd32(sp + 4) + rd32(0x4c78e0), n > 0 ? (size_t)n * (depth <= 8 ? 1 : depth <= 16 ? 2 : 4) : 0, 3, "row copy");
}

void f_004a070c(X86 *c) {
    if (check < 0) check = getenv("NFSPC_SPAN_CHECK") ? 200000 : 0;
    if (!check || nfs1_capturing) { span(c); return; }
    if (!--check) x86_log("[nfs1] span check: spans done\n");
    uint32_t sp = c->r[ESP];
    int32_t n = (int32_t)rd32(sp + 36);
    compare(c, orig_f_004a070c, span, rd32(sp + 8), n > 0 ? (size_t)n : 0, 9, "span");
}

static int check3 = -1;
void f_004a02d8(X86 *c) {
    if (check3 < 0) check3 = getenv("NFSPC_SPAN_CHECK") ? 200000 : 0;
    if (!check3 || nfs1_capturing) { span_t(c); return; }
    if (!--check3) x86_log("[nfs1] span check: transparent spans done\n");
    uint32_t sp = c->r[ESP];
    int32_t n = (int32_t)rd32(sp + 36);
    compare(c, orig_f_004a02d8, span_t, rd32(sp + 8), n > 0 ? (size_t)n : 0, 9, "transparent span");
}
