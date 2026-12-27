/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * A DLL of the game's own (for example a sound driver DLL) lifted as a second module: the loader maps the player's
 * file at the base it was lifted for (tools/recomp/x86lift.py --base), applies its base relocations, fills its import table
 * with runtime thunks and registers its lifted functions. LoadLibraryA of its name returns that base and
 * GetProcAddress reads its export table. Written from Microsoft's PE/COFF specification. */
#include "win32.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct { char name[64]; uint32_t base, entry; int attached; } Module;
static Module mods[8];
static unsigned nmods;

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

int win32_load_module(const char *file, uint32_t base, const struct x86_fn_entry *fns, unsigned nfns) {
    char path[1200];
    if (!win32_host_path(file, path, sizeof path)) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) { x86_log("[module] %s not found\n", file); return -1; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)n);
    if (fread(d, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(d); return -1; }
    fclose(f);
    uint32_t pe = le32(d + 0x3c);
    if ((long)pe + 248 > n || memcmp(d + pe, "PE\0\0", 4)) { free(d); x86_fatal("%s is not a PE file", file); }
    unsigned nsec = le16(d + pe + 6), optsz = le16(d + pe + 20);
    const uint8_t *o = d + pe + 24;
    uint32_t pref = le32(o + 28), delta = base - pref, entry = le32(o + 16);
    memcpy(M + base, d, 0x400);
    struct { uint32_t va, vsize, raw, rsize; } s[16];
    if (nsec > 16) x86_fatal("%s: too many sections", file);
    for (unsigned k = 0; k < nsec; k++) {
        const uint8_t *h = o + optsz + 40 * k;
        s[k].vsize = le32(h + 8); s[k].va = le32(h + 12); s[k].rsize = le32(h + 16); s[k].raw = le32(h + 20);
    }
    for (unsigned k = 0; k < nsec; k++)
        if (!s[k].vsize) s[k].vsize = k + 1 < nsec ? s[k + 1].va - s[k].va : (s[k].rsize + 0xfff) & ~0xfffu;
    for (unsigned k = 0; k < nsec; k++) {
        if (!s[k].raw) continue;
        uint32_t len = s[k].rsize < s[k].vsize ? s[k].rsize : s[k].vsize;
        memcpy(M + base + s[k].va, d + s[k].raw, len);
    }
    free(d);
    /* base relocations (HIGHLOW) */
    uint32_t rr = le32(o + 96 + 5 * 8), rs = le32(o + 96 + 5 * 8 + 4), nrel = 0;
    for (uint32_t r = rr; r < rr + rs;) {
        uint32_t page = rd32(base + r), blk = rd32(base + r + 4);
        if (!blk) break;
        for (uint32_t k = 0; k < (blk - 8) / 2; k++) {
            uint16_t e = rd16(base + r + 8 + 2 * k);
            if (e >> 12 == 3) { uint32_t a = base + page + (e & 0xfff); wr32(a, rd32(a) + delta); nrel++; }
        }
        r += blk;
    }
    /* imports */
    unsigned nimp = 0;
    for (uint32_t r = le32(o + 96 + 8);; r += 20) {
        uint32_t ilt = rd32(base + r), nm = rd32(base + r + 12), iat = rd32(base + r + 16);
        if (!nm) break;
        char dll[64];
        snprintf(dll, sizeof dll, "%s", gstr(base + nm));
        for (char *q = dll; *q; q++) *q = (char)(*q >= 'A' && *q <= 'Z' ? *q + 32 : *q);
        for (uint32_t q = ilt ? ilt : iat, slot = iat;; q += 4, slot += 4) {
            uint32_t e = rd32(base + q);
            if (!e) break;
            char name[160];
            if (e & 0x80000000u) snprintf(name, sizeof name, "%s!#%u", dll, e & 0xffff);
            else snprintf(name, sizeof name, "%s!%s", dll, gstr(base + e + 2));
            wr32(base + slot, win32_import(name));
            nimp++;
        }
    }
    x86_add_functions(fns, nfns);
    if (nmods < 8) {
        const char *b = strrchr(file, '\\');
        snprintf(mods[nmods].name, sizeof mods[nmods].name, "%s", b ? b + 1 : file);
        mods[nmods].base = base;
        mods[nmods++].entry = entry ? base + entry : 0;
    }
    x86_log("[module] %s at %08x: %u relocations, %u imports, %u lifted functions\n", file, base, nrel, nimp, nfns);
    return 0;
}

/* The game's LoadLibraryA of a module: its entry point (DllMain) with DLL_PROCESS_ATTACH, once, as Windows does. An
 * MSVC DLL sets up its C runtime there (heap, the floating-point formatting of printf: without it R6002). */
void win32_module_attach(X86 *c, uint32_t base) {
    for (unsigned k = 0; k < nmods; k++)
        if (mods[k].base == base && mods[k].entry && !mods[k].attached) {
            mods[k].attached = 1;
            uint32_t a[3] = { base, 1, 0 };
            uint32_t r = x86_callback(c, mods[k].entry, 3, a);
            x86_log("[module] %s: DllMain(PROCESS_ATTACH) -> %u\n", mods[k].name, r);
        }
}

uint32_t win32_module_handle(const char *name) {
    const char *b = strrchr(name, '\\');
    b = b ? b + 1 : name;
    for (unsigned k = 0; k < nmods; k++) {
        size_t n = strlen(mods[k].name);
        if (!strncasecmp(b, mods[k].name, n) && (!b[n] || !strcasecmp(b + n, ".dll"))) return mods[k].base;
        char stem[64];
        snprintf(stem, sizeof stem, "%s", mods[k].name);
        char *dot = strrchr(stem, '.');
        if (dot && !strchr(b, '.') && (size_t)(dot - stem) == strlen(b) && !strncasecmp(b, stem, strlen(b))) return mods[k].base;
    }
    return 0;
}

/* the export table: by name, or by ordinal (name < 0x10000) */
uint32_t win32_module_proc(uint32_t base, uint32_t name) {
    int known = 0;
    for (unsigned k = 0; k < nmods; k++) known |= mods[k].base == base;
    if (!known) return 0;
    uint32_t pe = base + rd32(base + 0x3c), e = rd32(pe + 24 + 96);
    if (!e) return 0;
    e += base;
    uint32_t ord_base = rd32(e + 16), nf = rd32(e + 20), nn = rd32(e + 24);
    uint32_t fa = base + rd32(e + 28), na = base + rd32(e + 32), oa = base + rd32(e + 36);
    if (name < 0x10000) return name - ord_base < nf ? base + rd32(fa + 4 * (name - ord_base)) : 0;
    for (uint32_t k = 0; k < nn; k++)
        if (!strcmp(gstr(base + rd32(na + 4 * k)), gstr(name))) return base + rd32(fa + 4u * rd16(oa + 2 * k));
    return 0;
}
