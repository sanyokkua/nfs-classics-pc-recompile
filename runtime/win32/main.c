/* SPDX-License-Identifier: GPL-3.0-or-later
 * The loader for a lifted Windows 9x game: maps the player's own executable at its base (data sections are needed at
 * run time; the code itself runs from the generated C), fills the import table with runtime thunks, sets up the main
 * thread and calls the entry point.
 *
 * Environment: NFSPC_GAME_DIR (the game folder: disc contents or an installed copy; default game/ in the player folder,
 * where the installer puts it), NFSPC_EXE (file name inside it,
 * default game_exe), NFSPC_SAVE_DIR (where written files go; default save/ in the player folder,
 * ~/Library/Application Support/<title>/save), NFSPC_TRACE_API=1. */
#include "win32.h"
#include "../host/host.h"
#include "../glide/glide.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

extern const uint32_t x86_entry;
uint32_t win32_main_tib(uint32_t stack_top);
void win32_set_command_line(const char *s);
extern uint32_t win32_image_base;

static uint8_t *read_file(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)sz);
    if (fread(d, 1, (size_t)sz, f) != (size_t)sz) { free(d); d = NULL; }
    fclose(f);
    *n = (size_t)sz;
    return d;
}

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* maps the PE image at its preferred base and fills the IAT */
static void load_pe(const uint8_t *d, size_t n) {
    uint32_t pe = le32(d + 0x3c);
    if (pe + 248 > n || memcmp(d + pe, "PE\0\0", 4)) x86_fatal("not a PE executable");
    unsigned nsec = le16(d + pe + 6), optsz = le16(d + pe + 20);
    const uint8_t *o = d + pe + 24;
    uint32_t base = le32(o + 28), imp_rva = le32(o + 96 + 8);
    win32_image_base = base;
    struct { uint32_t va, vsize, raw, rsize; } s[32];
    if (nsec > 32) x86_fatal("too many sections");
    for (unsigned k = 0; k < nsec; k++) {
        const uint8_t *h = o + optsz + 40 * k;
        s[k].vsize = le32(h + 8);
        s[k].va = le32(h + 12);
        s[k].rsize = le32(h + 16);
        s[k].raw = le32(h + 20);
    }
    /* Watcom writes virtual size 0: the section then extends to the next one (sections are in address order) */
    for (unsigned k = 0; k < nsec; k++)
        if (!s[k].vsize)
            s[k].vsize = k + 1 < nsec ? s[k + 1].va - s[k].va : (s[k].rsize + 0xfff) & ~0xfffu;
    memcpy(M + base, d, 0x400);
    for (unsigned k = 0; k < nsec; k++) {
        uint32_t len = s[k].rsize < s[k].vsize ? s[k].rsize : s[k].vsize;
        if (!s[k].raw) continue;          /* uninitialised data (.bss): Watcom gives it a raw size but no file data */
        if (s[k].raw + len > n) x86_fatal("section %u outside the file", k);
        memcpy(M + base + s[k].va, d + s[k].raw, len);
    }
    unsigned nimp = 0;
    for (uint32_t r = imp_rva;; r += 20) {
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
    x86_log("[loader] image at %08x, %u sections, %u imports, entry %08x\n", base, nsec, nimp, x86_entry);
}

/* per-game set-up (games/<id>/<id>.c): what the original installer wrote */
__attribute__((weak)) void game_setup(void) {}

static int game_main(void *arg) {
    (void)arg;
    x86_lock();
    X86 *c = x86_new_context();
    win32_main_ctx = c;
    x86_fs_base = win32_main_tib(c->r[ESP] + 64);
    x86_callback(c, x86_entry, 0, NULL);
    x86_log("[loader] the entry point returned (eax %08x)\n", c->r[EAX]);
    x86_unlock();
    return (int)c->r[EAX];
}

/* the game's title (the player folder's name) and its executable: a game's own files may define them (strong) */
__attribute__((weak)) const char game_title[] = "The Need for Speed SE (PC)";
__attribute__((weak)) const char game_exe[] = "NFS_WIN.EXE";
#define kTitle game_title

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    const char *gd = getenv("NFSPC_GAME_DIR");
    char dflt[PATH_MAX];
    if (!gd && host_init(kTitle) == 0) {            /* an installed app: the folder the installer imported into */
        snprintf(dflt, sizeof dflt, "%s/game", host_dir("root"));
        gd = dflt;
    }
    if (!gd) { fprintf(stderr, "set NFSPC_GAME_DIR to the game folder\n"); return 2; }
    /* absolute: a windowed run works in the player folder */
    char abs[PATH_MAX];
    snprintf(win32_game_dir, sizeof win32_game_dir, "%s", realpath(gd, abs) ? abs : gd);
    const char *sd = getenv("NFSPC_SAVE_DIR");
    if (!sd) {
        if (host_init(kTitle) != 0) { fprintf(stderr, "cannot make the player folder\n"); return 2; }
        sd = host_dir("save");
    }
    mkdir(sd, 0755);
    snprintf(win32_save_dir, sizeof win32_save_dir, "%s", realpath(sd, abs) ? abs : sd);
    win32_trace = getenv("NFSPC_TRACE_API") ? atoi(getenv("NFSPC_TRACE_API")) : 0;
    x86_trace_thunks = win32_trace >= 2;
    const char *exe = getenv("NFSPC_EXE") ? getenv("NFSPC_EXE") : game_exe;

    x86_mem_init();
    win32_init_kernel32();
    win32_init_user32();
    win32_init_ddraw();
    win32_init_dsound();
    win32_init_winmm();
    win32_init_stubs();
    if (!getenv("NFSPC_NOMORE")) win32_init_more();
    if (!getenv("NFSPC_NODI")) win32_init_dinput();
    glide_init();
    game_setup();

    char path[1200];
    if (!win32_host_path(exe, path, sizeof path)) x86_fatal("cannot resolve %s", exe);
    size_t n;
    uint8_t *d = read_file(path, &n);
    if (!d) x86_fatal("cannot read %s", path);
    load_pe(d, n);
    free(d);
    win32_set_cwd("C:\\");
    char cl[256];
    snprintf(cl, sizeof cl, "%s", exe);
    win32_set_command_line(cl);
    return host_run(game_main, NULL, kTitle);
}
