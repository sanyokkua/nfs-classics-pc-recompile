/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * version.dll: a file's version resource (RT_VERSION in its PE resource directory), first needed by one game, which
 * reads its own FileVersion at start ("files are corrupted" without it). The block is the file's VS_VERSIONINFO (UTF-16
 * keys and strings, as in a 32-bit PE); as on Windows, GetFileVersionInfoSizeA reports twice its size and the second
 * half holds the ANSI copies VerQueryValueA hands out for string values. Also kernel32's resource calls on a loaded
 * image (FindResourceA, LoadResource, LockResource, SizeofResource: first needed by one game with a community patch).
 * Written from Microsoft's PE/COFF specification and the VS_VERSIONINFO documentation. */
#include "win32.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* the version block of a guest path: malloc'd copy and its size, or NULL */
static uint8_t *version_block(const char *guest, uint32_t *size) {
    char path[1024];
    if (!guest || !win32_host_path(guest, path, sizeof path)) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)n), *out = NULL;
    if (n < 0x200 || fread(d, 1, (size_t)n, f) != (size_t)n) goto done;
    uint32_t pe = le32(d + 0x3c);
    if ((long)pe + 248 > n || memcmp(d + pe, "PE\0\0", 4)) goto done;
    unsigned nsec = le16(d + pe + 6), optsz = le16(d + pe + 20);
    const uint8_t *o = d + pe + 24;
    uint32_t rsrc = le32(o + 96 + 2 * 8);
    if (!rsrc) goto done;
    /* rva -> file offset */
    #define OFF(rva) ({ uint32_t r_ = (rva), f_ = 0xffffffffu; \
        for (unsigned k_ = 0; k_ < nsec; k_++) { const uint8_t *h_ = o + optsz + 40 * k_; \
            uint32_t va_ = le32(h_ + 12), sz_ = le32(h_ + 16), raw_ = le32(h_ + 20); \
            if (r_ >= va_ && r_ < va_ + sz_) f_ = raw_ + r_ - va_; } f_; })
    uint32_t root = OFF(rsrc);
    if (root == 0xffffffffu) goto done;
    /* three levels: type 16 (RT_VERSION), the first name, the first language */
    uint32_t dir = root, want = 16;
    for (int level = 0; level < 3; level++) {
        if (dir + 16 > (uint32_t)n) goto done;
        unsigned cnt = le16(d + dir + 12) + le16(d + dir + 14), k;
        uint32_t ent = 0;
        for (k = 0; k < cnt; k++) {
            uint32_t id = le32(d + dir + 16 + 8 * k);
            if (level || id == want) { ent = le32(d + dir + 20 + 8 * k); break; }
        }
        if (k == cnt) goto done;
        if (level < 2) { if (!(ent & 0x80000000u)) goto done; dir = root + (ent & 0x7fffffffu); }
        else dir = root + ent;          /* a data entry: rva, size */
    }
    uint32_t at = OFF(le32(d + dir)), sz = le32(d + dir + 4);
    if (at == 0xffffffffu || at + sz > (uint32_t)n) goto done;
    out = malloc(sz);
    memcpy(out, d + at, sz);
    *size = sz;
done:
    free(d);
    fclose(f);
    return out;
}

static void GetFileVersionInfoSizeA(X86 *c) {
    uint32_t sz = 0;
    uint8_t *b = version_block(gstr(ARG(0)), &sz);
    free(b);
    TRACE("GetFileVersionInfoSizeA \"%s\" -> %u", gstr(ARG(0)), b ? 2 * sz : 0);
    if (ARG(1)) wr32(ARG(1), 0);
    RET(c, 2, b ? 2 * sz : 0);
}
static void GetFileVersionInfoA(X86 *c) {
    uint32_t sz = 0, room = ARG(2), dst = ARG(3);
    uint8_t *b = version_block(gstr(ARG(0)), &sz);
    if (!b || room < 2 * sz) { free(b); RET(c, 4, 0); return; }
    memcpy(M + dst, b, sz);
    memset(M + dst + sz, 0, sz);
    free(b);
    RET(c, 4, 1);
}

/* a block: wLength, wValueLength, wType (1 text), key (UTF-16, 0-ended), value at a 4-byte boundary, children after */
static int key_is(uint32_t blk, const char *name, size_t len) {
    uint32_t k = blk + 6;
    for (size_t i = 0; i < len; i++, k += 2)
        if ((rd16(k) | 0x20) != ((uint8_t)name[i] | 0x20)) return 0;
    return rd16(k) == 0;
}
static uint32_t key_end(uint32_t blk) { uint32_t k = blk + 6; while (rd16(k)) k += 2; return (k + 2 + 3) & ~3u; }

/* VerQueryValueA(block, sub-block, *value pointer, *length) */
static void VerQueryValueA(X86 *c) {
    uint32_t base = ARG(0), blk = base;
    const char *p = gstr(ARG(1));
    while (*p == '\\') p++;
    while (*p) {
        const char *e = strchr(p, '\\');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        uint32_t end = blk + rd16(blk), ch = (key_end(blk) + rd16(blk + 2) * (rd16(blk + 4) ? 2 : 1) + 3) & ~3u, found = 0;
        for (; ch < end && rd16(ch); ch = (ch + rd16(ch) + 3) & ~3u)
            if (key_is(ch, p, len)) { found = ch; break; }
        if (!found) { TRACE("VerQueryValueA \"%s\" -> none", gstr(ARG(1))); RET(c, 4, 0); return; }
        blk = found;
        p += len;
        while (*p == '\\') p++;
    }
    uint32_t val = key_end(blk), vlen = rd16(blk + 2);
    if (rd16(blk + 4) == 1 && blk != base) {        /* text: an ANSI copy in the block's second half */
        uint32_t total = rd16(base), a = base + total + (val - base) / 2;
        uint32_t i = 0;
        for (; i < vlen && rd16(val + 2 * i); i++) M[a + i] = (uint8_t)rd16(val + 2 * i);
        M[a + i] = 0;
        val = a;
        vlen = i + 1;
    }
    TRACE("VerQueryValueA \"%s\" -> %u bytes", gstr(ARG(1)), vlen);
    if (ARG(2)) wr32(ARG(2), val);
    if (ARG(3)) wr32(ARG(3), vlen);
    RET(c, 4, vlen != 0);
}

/* ---- resources of a loaded image (the game's, or a lifted module's: its headers are at its base). A name or type is
 * a number (high word 0, or "#123") or a string matched without case against the directory's UTF-16 names. The handle
 * of a found resource is the address of its data entry (rva, size). */
extern uint32_t win32_image_base;
static int res_match(uint32_t root, uint32_t id, uint32_t key) {
    if (key >> 16 == 0) return !(id & 0x80000000u) && id == key;
    const char *s = gstr(key);
    if (s[0] == '#') return !(id & 0x80000000u) && id == (uint32_t)strtoul(s + 1, NULL, 10);
    if (!(id & 0x80000000u)) return 0;
    uint32_t str = root + (id & 0x7fffffffu);
    unsigned n = rd16(str);
    if (strlen(s) != n) return 0;
    for (unsigned k = 0; k < n; k++) {
        unsigned a = rd16(str + 2 + 2 * k), b = (unsigned char)s[k];
        if ((a < 128 ? (unsigned)toupper((int)a) : a) != (unsigned)toupper((int)b)) return 0;
    }
    return 1;
}
static void FindResourceA(X86 *c) {          /* (module, name, type) */
    uint32_t base = ARG(0) ? ARG(0) : win32_image_base, pe = base + rd32(base + 0x3c);
    uint32_t rva = rd32(pe + 24 + 96 + 2 * 8), root = base + rva, dir = root, found = 0;
    uint32_t keys[2] = { ARG(2), ARG(1) };
    for (int level = 0; rva && level < 3; level++) {
        unsigned cnt = rd16(dir + 12) + rd16(dir + 14), k;
        uint32_t ent = 0;
        for (k = 0; k < cnt; k++)
            if (level == 2 || res_match(root, rd32(dir + 16 + 8 * k), keys[level])) { ent = rd32(dir + 20 + 8 * k); break; }
        if (k == cnt) break;
        if (level < 2) { if (!(ent & 0x80000000u)) break; dir = root + (ent & 0x7fffffffu); }
        else found = root + ent;     /* the first language */
    }
    TRACE("FindResourceA %08x %s %s -> %08x", base, ARG(1) >> 16 ? gstr(ARG(1)) : "(id)", ARG(2) >> 16 ? gstr(ARG(2)) : "(id)", found);
    if (!found) win32_set_last_error(1813);      /* ERROR_RESOURCE_TYPE_NOT_FOUND */
    RET(c, 3, found);
}
static void LoadResource(X86 *c) {           /* (module, resource) -> the data */
    uint32_t base = ARG(0) ? ARG(0) : win32_image_base;
    RET(c, 2, ARG(1) ? base + rd32(ARG(1)) : 0);
}
static void LockResource(X86 *c) { RET(c, 1, ARG(0)); }
static void SizeofResource(X86 *c) { RET(c, 2, ARG(1) ? rd32(ARG(1) + 4) : 0); }

void win32_init_version(void) {
    static const Win32Export exports[] = {
        {"version.dll!GetFileVersionInfoSizeA", GetFileVersionInfoSizeA},
        {"version.dll!GetFileVersionInfoA", GetFileVersionInfoA}, {"version.dll!VerQueryValueA", VerQueryValueA},
        {"kernel32.dll!FindResourceA", FindResourceA}, {"kernel32.dll!LoadResource", LoadResource},
        {"kernel32.dll!LockResource", LockResource}, {"kernel32.dll!SizeofResource", SizeofResource},
        {NULL, NULL},
    };
    win32_register(exports);
}
