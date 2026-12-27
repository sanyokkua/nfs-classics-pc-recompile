/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * Win32 layer core: import table, handles, COM objects, guest paths. */
#include "win32.h"

#include <ctype.h>
#include <dirent.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

int win32_trace;
char win32_game_dir[1024];
char win32_save_dir[1024];

/* ---- imports */
#define MAX_EXPORTS 2048
static Win32Export exports[MAX_EXPORTS];
static unsigned nexports;

void win32_register(const Win32Export *list) {
    for (; list->name; list++) {
        if (nexports == MAX_EXPORTS) x86_fatal("too many exports");
        exports[nexports++] = *list;
    }
}

static void missing_import(X86 *c) {
    x86_fatal("the game called %s, which this runtime does not implement (return address %08x)",
              x86_current_thunk ? x86_current_thunk : "an import", rd32(c->r[ESP]));
}

uint32_t win32_import(const char *name) {
    for (unsigned k = 0; k < nexports; k++)
        if (!strcasecmp(exports[k].name, name)) return x86_thunk(exports[k].fn, exports[k].name);
    x86_log("[win32] import not implemented (stops when called): %s\n", name);
    return x86_thunk(missing_import, strdup(name));
}

/* the import "<any dll>!name" that is implemented, or 0 (GetProcAddress on GetModuleHandleA's generic handle) */
uint32_t win32_import_any_dll(const char *name) {
    for (unsigned k = 0; k < nexports; k++) {
        const char *b = strchr(exports[k].name, '!');
        if (b && !strcasecmp(b + 1, name)) return x86_thunk(exports[k].fn, exports[k].name);
    }
    return 0;
}
int win32_import_implemented(const char *name) {
    for (unsigned k = 0; k < nexports; k++)
        if (!strcasecmp(exports[k].name, name)) return 1;
    return 0;
}

/* ---- last error */
static __thread uint32_t last_error;
void win32_set_last_error(uint32_t e) { last_error = e; }
uint32_t win32_get_last_error(void) { return last_error; }

/* ---- handles */
#define MAX_HANDLES 4096
static Handle handles[MAX_HANDLES];
static pthread_mutex_t hlock = PTHREAD_MUTEX_INITIALIZER;

uint32_t handle_new(int type, void *obj) {
    pthread_mutex_lock(&hlock);
    for (unsigned k = 1; k < MAX_HANDLES; k++)
        if (handles[k].type == H_FREE) {
            handles[k].type = type;
            handles[k].obj = obj;
            pthread_mutex_unlock(&hlock);
            return 0x100 + 4 * k;
        }
    pthread_mutex_unlock(&hlock);
    x86_fatal("out of handles");
}

Handle *handle_get(uint32_t h, int type) {
    if (h < 0x100 || (h - 0x100) & 3) return NULL;
    unsigned k = (h - 0x100) / 4;
    if (k >= MAX_HANDLES || handles[k].type == H_FREE) return NULL;
    if (type && handles[k].type != type) return NULL;
    return &handles[k];
}

void handle_close(uint32_t h) {
    Handle *p = handle_get(h, 0);
    if (p) { p->type = H_FREE; p->obj = NULL; }
}

uint32_t gstrdup(const char *s) {
    size_t n = strlen(s) + 1;
    uint32_t a = x86_alloc((uint32_t)n, 16);
    memcpy(M + a, s, n);
    return a;
}

/* ---- COM */
uint32_t com_vtable(const ComMethod *methods, int n) {
    uint32_t v = x86_alloc(4 * n, 16);
    for (int k = 0; k < n; k++) wr32(v + 4 * k, x86_thunk(methods[k].fn, methods[k].name));
    return v;
}

#define MAX_COM 4096
static void *com_hosts[MAX_COM];
static unsigned ncom;

uint32_t com_new(uint32_t vtbl, uint32_t extra, void *host) {
    uint32_t o = x86_alloc(12 + extra, 16);
    wr32(o, vtbl);
    wr32(o + 4, 1);
    if (ncom == MAX_COM) x86_fatal("too many COM objects");
    com_hosts[ncom] = host;
    wr32(o + 8, ncom++);
    return o;
}

void *com_host(uint32_t obj) { return obj ? com_hosts[rd32(obj + 8)] : NULL; }

void com_AddRef(X86 *c) { uint32_t o = ARG(0); wr32(o + 4, rd32(o + 4) + 1); RET(c, 1, rd32(o + 4)); }
void com_Release(X86 *c) {
    uint32_t o = ARG(0), n = rd32(o + 4);
    if (n) wr32(o + 4, --n);
    RET(c, 1, n);
}

/* ---- paths: any drive letter means the game folder; names match case-insensitively. Files the game writes go to
 * the save folder, and a read looks there first. */
static int ci_resolve(const char *root, const char *rel, char *out, size_t n) {
    char cur[1024];
    snprintf(cur, sizeof cur, "%s", root);
    const char *p = rel;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *e = strchr(p, '/');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        char comp[256];
        if (len >= sizeof comp) return 0;
        memcpy(comp, p, len);
        comp[len] = 0;
        p += len;
        if (!strcmp(comp, ".")) continue;
        DIR *d = opendir(cur);
        int found = 0;
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)))
                if (!strcasecmp(de->d_name, comp)) {
                    size_t l = strlen(cur);
                    snprintf(cur + l, sizeof cur - l, "/%s", de->d_name);
                    found = 1;
                    break;
                }
            closedir(d);
        }
        if (!found) {                             /* the rest as given: a file to create */
            size_t l = strlen(cur);
            snprintf(cur + l, sizeof cur - l, "/%s%s", comp, p);
            snprintf(out, n, "%s", cur);
            return 0;
        }
    }
    snprintf(out, n, "%s", cur);
    return 1;
}

/* the same folder in the game folder for a folder in the save folder (FindFirstFileA lists both): 1 if it exists */
int win32_game_twin(const char *dir, char *out, size_t n) {
    size_t k = strlen(win32_save_dir);
    if (!win32_save_dir[0] || strncmp(dir, win32_save_dir, k) || (dir[k] && dir[k] != '/')) return 0;
    return ci_resolve(win32_game_dir, dir + k, out, n);
}
/* a name in a folder, any case: 1 if it is there */
int win32_ci_exists(const char *dir, const char *name) {
    char out[1200];
    return ci_resolve(dir, name, out, sizeof out);
}

static char cwd_rel[512] = "";                   /* the guest's current directory, relative to the game folder */

const char *win32_host_path(const char *guest, char *out, size_t n) {
    char rel[1024];
    const char *g = guest;
    if (isalpha((unsigned char)g[0]) && g[1] == ':') g += 2;
    if (g[0] == '\\' || g[0] == '/')
        snprintf(rel, sizeof rel, "%s", g);
    else
        snprintf(rel, sizeof rel, "%s/%s", cwd_rel, g);
    for (char *q = rel; *q; q++) if (*q == '\\') *q = '/';
    if (win32_save_dir[0] && ci_resolve(win32_save_dir, rel, out, n)) return out;
    if (ci_resolve(win32_game_dir, rel, out, n)) return out;
    /* an install folder name the game remembers (C:\GAME\...): drop the first component once */
    const char *slash = strchr(rel + 1, '/');
    if (slash && win32_save_dir[0] && ci_resolve(win32_save_dir, slash, out, n)) return out;
    if (slash && ci_resolve(win32_game_dir, slash, out, n)) return out;
    if (win32_save_dir[0]) {
        ci_resolve(win32_save_dir, rel, out, n);
        return out;
    }
    ci_resolve(win32_game_dir, rel, out, n);
    return out;
}

void win32_set_cwd(const char *guest) {
    const char *g = guest;
    if (isalpha((unsigned char)g[0]) && g[1] == ':') g += 2;
    snprintf(cwd_rel, sizeof cwd_rel, "%s", g);
    for (char *q = cwd_rel; *q; q++) if (*q == '\\') *q = '/';
}

const char *win32_get_cwd(void) { return cwd_rel; }

/* ---- privileged instructions: a Windows 9x game reaches them only in dead DOS paths; they stop with their place */
void x86_int(X86 *c, uint8_t n) { x86_fatal("int %02xh in a Windows program (esp %08x)", n, c->r[ESP]); }
uint32_t x86_in(X86 *c, uint16_t port, int size) {
    (void)c;
    x86_log("[win32] in %d-bit from port %04x ignored\n", size * 8, port);
    return 0xffffffffu;
}
void x86_out(X86 *c, uint16_t port, uint32_t v, int size) {
    (void)c;
    x86_log("[win32] out %d-bit %x to port %04x ignored\n", size * 8, v, port);
}
void x86_cli(X86 *c) { (void)c; }
/* rdtsc: the game times things with it (one game: only when cpuid reports a TSC); a steady 450 MHz count of the host's
 * monotonic clock. cpuid: a Pentium II without MMX, so games take their plain x86 paths (their MMX code is not lifted). */
void x86_rdtsc(X86 *c) {
    uint64_t t = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 20 * 9;
    c->r[EAX] = (uint32_t)t;
    c->r[EDX] = (uint32_t)(t >> 32);
}
void x86_cpuid(X86 *c) {
    uint32_t leaf = c->r[EAX];
    c->r[EAX] = c->r[EBX] = c->r[ECX] = c->r[EDX] = 0;
    if (leaf == 0) {
        c->r[EAX] = 1;
        c->r[EBX] = 0x756e6547; c->r[EDX] = 0x49656e69; c->r[ECX] = 0x6c65746e;   /* "GenuineIntel" */
    } else if (leaf == 1) {
        c->r[EAX] = 0x652;                       /* family 6, model 5 */
        c->r[EDX] = 0x8111;                      /* FPU, TSC, CX8, CMOV */
    }
}
void x86_sti(X86 *c) { (void)c; }
