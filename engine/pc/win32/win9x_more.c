/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * More of kernel32/user32/advapi32 for Windows 9x games (first needed by one game): critical sections, virtual memory,
 * file mappings (read-only views), drives and volumes, code pages, console/exception no-ops, window hooks (accepted,
 * never called), thread messages and a registry holding what a game layer set (win32_reg_set). Written from the Win32 documentation. */
#include "win32.h"
#include "../host/host.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

uint32_t win32_current_thread_id(void);          /* kernel32.c */

/* ---- critical sections: the CRITICAL_SECTION's own words (+8 recursion, +12 owner, +16 the first waiting thread).
 * Guest code runs one thread at a time under the guest lock, so test-and-set needs no atomics; a waiter sleeps with
 * the lock dropped. Leave hands a section with a waiter to that waiter (owner set, count 0), as Windows wakes it:
 * without it the owner took the section again before the sleeper woke, and a busy owner starved it (one game's movie loop
 * and its sound thread: fills 20-60 ms apart, crackle). */
static void InitializeCriticalSection(X86 *c) { memset(M + ARG(0), 0, 24); RET(c, 1, 0); }
static void DeleteCriticalSection(X86 *c) { RET(c, 1, 0); }
static void EnterCriticalSection(X86 *c) {
    uint32_t cs = ARG(0), me = win32_current_thread_id();
    for (;;) {
        uint32_t n = rd32(cs + 8), owner = rd32(cs + 12);
        if (owner == me || (!n && !owner)) break;           /* free, ours, or handed to us */
        if (!rd32(cs + 16)) wr32(cs + 16, me);
        win32_unlocked_sleep_ns(200000);
    }
    if (rd32(cs + 16) == me) wr32(cs + 16, 0);
    wr32(cs + 12, me);
    wr32(cs + 8, rd32(cs + 8) + 1);
    RET(c, 1, 0);
}
static void LeaveCriticalSection(X86 *c) {
    uint32_t cs = ARG(0), me = win32_current_thread_id();
    if (rd32(cs + 8) && rd32(cs + 12) == me) {
        wr32(cs + 8, rd32(cs + 8) - 1);
        if (!rd32(cs + 8)) {
            uint32_t next = rd32(cs + 16);
            wr32(cs + 12, next != me ? next : 0);
            wr32(cs + 16, 0);
        }
    }
    RET(c, 1, 0);
}

/* ---- virtual memory: a reservation is committed at once (the runtime's memory is zeroed) */
enum { MEM_COMMIT = 0x1000, MEM_RELEASE = 0x8000 };
static void VirtualAlloc(X86 *c) {
    uint32_t want = ARG(0), size = ARG(1);
    uint32_t a = want ? want : x86_alloc((size + 0xfff) & ~0xfffu, 65536);   /* commit inside a reservation: as is */
    TRACE("VirtualAlloc %08x %u %x -> %08x", want, size, ARG(2), a);
    RET(c, 4, a);
}
static void VirtualFree(X86 *c) { if (ARG(2) & MEM_RELEASE) x86_free(ARG(0)); RET(c, 3, 1); }
static void VirtualProtect(X86 *c) { if (ARG(3)) wr32(ARG(3), 4); RET(c, 4, 1); }
/* MEMORY_BASIC_INFORMATION: the current thread's stack (from its TIB) or one page */
static void VirtualQuery(X86 *c) {
    uint32_t a = ARG(0), mbi = ARG(1), page = a & ~0xfffu;
    uint32_t top = x86_fs_base ? rd32(x86_fs_base + 4) : 0, low = x86_fs_base ? rd32(x86_fs_base + 8) : 0;
    int stack = a >= low && a < top;
    memset(M + mbi, 0, 28);
    wr32(mbi + 0, page);
    wr32(mbi + 4, stack ? low : page);
    wr32(mbi + 8, 4);                   /* PAGE_READWRITE */
    wr32(mbi + 12, stack ? top - page : 0x1000);
    wr32(mbi + 16, MEM_COMMIT);
    wr32(mbi + 20, 4);
    wr32(mbi + 24, 0x20000);            /* MEM_PRIVATE */
    RET(c, 3, 28);
}
static void GetSystemInfo(X86 *c) {
    uint32_t p = ARG(0);
    memset(M + p, 0, 36);
    wr32(p + 4, 4096);                  /* page size */
    wr32(p + 8, 0x10000);
    wr32(p + 12, 0x7ffeffff);
    wr32(p + 16, 1);                    /* active processor mask */
    wr32(p + 20, 1);                    /* one processor */
    wr32(p + 24, 586);                  /* PROCESSOR_INTEL_PENTIUM */
    wr32(p + 28, 65536);                /* allocation granularity */
    wr16(p + 32, 5);                    /* level */
    RET(c, 1, 0);
}

/* ---- file mappings: a read-only view is a copy of the file */
typedef struct { uint32_t file; } Mapping;
static int fd_of_handle(uint32_t h) { Handle *p = handle_get(h, H_FILE); return p ? (int)(intptr_t)p->obj : -1; }
static void CreateFileMappingA(X86 *c) {
    if (fd_of_handle(ARG(0)) < 0) { RET(c, 6, 0); return; }
    Mapping *m = calloc(1, sizeof *m);
    m->file = ARG(0);
    RET(c, 6, handle_new(H_FILE + 100, m));
}
static void MapViewOfFile(X86 *c) {
    Handle *p = handle_get(ARG(0), H_FILE + 100);
    int fd = p ? fd_of_handle(((Mapping *)p->obj)->file) : -1;
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) { RET(c, 5, 0); return; }
    uint32_t off = ARG(3), n = ARG(4) ? ARG(4) : (uint32_t)st.st_size - off;
    uint32_t a = x86_alloc(n + 1, 4096);
    if (a && pread(fd, M + a, n, off) < 0) { x86_free(a); a = 0; }
    TRACE("MapViewOfFile %u bytes at %u -> %08x", n, off, a);
    RET(c, 5, a);
}
static void UnmapViewOfFile(X86 *c) { x86_free(ARG(0)); RET(c, 1, 1); }

/* ---- files */
static void SetEndOfFile(X86 *c) {
    int fd = fd_of_handle(ARG(0));
    off_t at = fd >= 0 ? lseek(fd, 0, SEEK_CUR) : -1;
    RET(c, 1, at >= 0 && !ftruncate(fd, at));
}
static void FlushFileBuffers(X86 *c) { RET(c, 1, fd_of_handle(ARG(0)) >= 0); }
static void MoveFileA(X86 *c) {
    char a[1200], b[1200];
    int ok = win32_host_path(gstr(ARG(0)), a, sizeof a) && win32_host_path(gstr(ARG(1)), b, sizeof b) && !rename(a, b);
    TRACE("MoveFileA \"%s\" -> \"%s\": %d", gstr(ARG(0)), gstr(ARG(1)), ok);
    RET(c, 2, ok);
}
static void SetFileAttributesA(X86 *c) { RET(c, 2, 1); }
static void GetFullPathNameA(X86 *c) {
    const char *n = gstr(ARG(0));
    char full[1200];
    if (isalpha((unsigned char)n[0]) && n[1] == ':') snprintf(full, sizeof full, "%s", n);
    else if (n[0] == '\\') snprintf(full, sizeof full, "C:%s", n);
    else {
        const char *cwd = win32_get_cwd();
        snprintf(full, sizeof full, "C:\\%s%s%s", cwd[0] == '/' || cwd[0] == '\\' ? cwd + 1 : cwd,
                 *cwd && cwd[1] && cwd[strlen(cwd) - 1] != '/' && cwd[strlen(cwd) - 1] != '\\' ? "\\" : "", n);
    }
    for (char *q = full; *q; q++) if (*q == '/') *q = '\\';
    uint32_t len = (uint32_t)strlen(full);
    if (ARG(1) > len) {
        memcpy(M + ARG(2), full, len + 1);
        if (ARG(3)) { char *s = strrchr(full, '\\'); wr32(ARG(3), ARG(2) + (uint32_t)(s ? s + 1 - full : 0)); }
        RET(c, 4, len);
    } else RET(c, 4, len + 1);
}

/* ---- drives: C: the hard disk (the game and save folders), D: the CD (the imported disc), as kernel32.c answers
 * GetDriveTypeA */
static void GetLogicalDrives(X86 *c) { RET(c, 0, 0xcu); }
static void GetLogicalDriveStringsA(X86 *c) {
    static const char s[] = "C:\\\0D:\\\0";
    if (ARG(0) >= sizeof s) memcpy(M + ARG(1), s, sizeof s);
    RET(c, 2, sizeof s - 1);
}
/* volume label: a game's own (game_volume_label, for example the disc's), else none */
__attribute__((weak)) const char game_volume_label[] = "";
static void GetVolumeInformationA(X86 *c) {
    const char *r = gstr(ARG(0));
    int cd = r && toupper((unsigned char)r[0]) == 'D';
    const char *label = cd ? game_volume_label : "HARDDISK";
    if (ARG(1) && ARG(2)) snprintf(gstr(ARG(1)), ARG(2), "%s", label);
    if (ARG(3)) wr32(ARG(3), cd ? 0x1997u : 0x12345678u);
    if (ARG(4)) wr32(ARG(4), cd ? 110 : 255);
    if (ARG(5)) wr32(ARG(5), cd ? 0x4 : 0x6);
    if (ARG(6) && ARG(7)) snprintf(gstr(ARG(6)), ARG(7), "%s", cd ? "CDFS" : "FAT");
    TRACE("GetVolumeInformationA \"%s\"", r ? r : "(null)");
    RET(c, 8, 1);
}
static void GetWindowsDirectoryA(X86 *c) {
    static const char d[] = "C:\\WINDOWS";
    if (ARG(1) >= sizeof d) memcpy(M + ARG(0), d, sizeof d);
    RET(c, 2, sizeof d - 1);
}

/* ---- code pages: Windows-1252 / 437, characters below 0x80 map one to one (the games' text is ASCII) */
static void GetACP(X86 *c) { RET(c, 0, 1252); }
static void GetOEMCP(X86 *c) { RET(c, 0, 437); }
static void GetCPInfo(X86 *c) {
    uint32_t p = ARG(1);
    memset(M + p, 0, 20);
    wr32(p, 1);                         /* MaxCharSize */
    wr8(p + 4, '?');
    RET(c, 2, 1);
}
static void MultiByteToWideChar(X86 *c) {
    uint32_t src = ARG(2), dst = ARG(4), cap = ARG(5);
    int32_t n = (int32_t)ARG(3);
    if (n < 0) n = (int32_t)strlen(gstr(src)) + 1;
    if (cap) { if ((uint32_t)n > cap) n = (int32_t)cap; for (int32_t k = 0; k < n; k++) wr16(dst + 2 * k, rd8(src + k)); }
    RET(c, 6, (uint32_t)n);
}
static void WideCharToMultiByte(X86 *c) {
    uint32_t src = ARG(2), dst = ARG(4), cap = ARG(5);
    int32_t n = (int32_t)ARG(3);
    if (n < 0) { n = 0; while (rd16(src + 2 * n)) n++; n++; }
    if (cap) { if ((uint32_t)n > cap) n = (int32_t)cap; for (int32_t k = 0; k < n; k++) { uint16_t w = rd16(src + 2 * k); wr8(dst + k, w < 256 ? (uint8_t)w : '?'); } }
    if (ARG(7)) wr32(ARG(7), 0);
    RET(c, 8, (uint32_t)n);
}
static void GetCommandLineW(X86 *c) {
    static uint32_t w;
    if (!w) { w = x86_alloc(64, 16); const char *s = "GAME.EXE"; for (int k = 0; s[k]; k++) wr16(w + 2 * k, s[k]); }
    RET(c, 0, w);
}
static void GetModuleFileNameW(X86 *c) { if (ARG(2)) wr16(ARG(1), 0); RET(c, 3, 0); }

/* ---- process odds and ends */
static void SetLastError(X86 *c) { win32_set_last_error(ARG(0)); RET(c, 1, 0); }
static void SetEnvironmentVariableA(X86 *c) { RET(c, 2, 1); }
static void SetEnvironmentVariableW(X86 *c) { RET(c, 2, 1); }
static void SetConsoleCtrlHandler(X86 *c) { RET(c, 2, 1); }
static void SetUnhandledExceptionFilter(X86 *c) { RET(c, 1, 0); }
static void UnhandledExceptionFilter(X86 *c) { RET(c, 1, 0); }
static void FreeLibrary(X86 *c) { RET(c, 1, 1); }
static void GetCommProperties(X86 *c) { RET(c, 2, 0); }

/* ---- user32 */
static void SetWindowsHookExA(X86 *c) { TRACE("SetWindowsHookExA %d", (int)ARG(0)); RET(c, 4, 0x00020020u); }
static void UnhookWindowsHookEx(X86 *c) { RET(c, 1, 1); }
static void CallNextHookEx(X86 *c) { RET(c, 4, 0); }
static void PostThreadMessageA(X86 *c) {
    TRACE("PostThreadMessageA %x msg %x %x %x", ARG(0), ARG(1), ARG(2), ARG(3));
    win32_post_message(0, ARG(1), ARG(2), ARG(3));
    RET(c, 4, 1);
}
static void FindWindowA(X86 *c) { RET(c, 2, 0); }
static void SetActiveWindow(X86 *c) { RET(c, 1, win32_main_hwnd); }
static void GetKeyboardType(X86 *c) { RET(c, 1, ARG(0) == 0 ? 4 : ARG(0) == 2 ? 12 : 0); }
static void CharUpperA(X86 *c) {
    uint32_t a = ARG(0);
    if (a < 0x10000) { RET(c, 1, (uint32_t)toupper((int)a)); return; }
    for (uint32_t p = a; rd8(p); p++) wr8(p, (uint8_t)toupper(rd8(p)));
    RET(c, 1, a);
}
static void CharUpperBuffA(X86 *c) {
    for (uint32_t k = 0; k < ARG(1); k++) wr8(ARG(0) + k, (uint8_t)toupper(rd8(ARG(0) + k)));
    RET(c, 2, ARG(1));
}

/* ---- ddraw.dll!DirectDrawEnumerateA: the primary display driver only */
static void DirectDrawEnumerateA(X86 *c) {
    uint32_t cb = ARG(0), ref = ARG(1);
    uint32_t desc = gstrdup("Primary Display Driver"), name = gstrdup("display");
    uint32_t a[4] = { 0, desc, name, ref };
    x86_callback(c, cb, 4, a);
    RET(c, 2, 0);
}
/* dsetup.dll!DirectXSetupGetVersion(&version, &revision): DirectX 5 (4.05.00.0155) */
static void DirectXSetupGetVersion(X86 *c) {
    if (ARG(0)) wr32(ARG(0), 0x00040005u);
    if (ARG(1)) wr32(ARG(1), 0x00000155u);
    RET(c, 2, 1);
}

/* ---- advapi32: a read-only registry holding only the values a game layer set (win32_reg_set: what the game's
 * installer wrote); the root key (HKEY_LOCAL_MACHINE ...) is ignored. Keys are opened by name, case-insensitively. */
typedef struct { char key[160], name[64]; uint32_t type, size; uint8_t data[260]; } RegValue;
static RegValue reg_values[32];
static unsigned reg_nvalues;
static char reg_keys[32][160];          /* open keys: handle 0x5000 + 4k */
static unsigned reg_nkeys;

void win32_reg_set(const char *key, const char *name, uint32_t type, const void *data, uint32_t size) {
    if (reg_nvalues >= 32 || size > sizeof reg_values[0].data) return;
    RegValue *v = &reg_values[reg_nvalues++];
    snprintf(v->key, sizeof v->key, "%s", key);
    snprintf(v->name, sizeof v->name, "%s", name);
    v->type = type; v->size = size;
    memcpy(v->data, data, size);
}
void win32_reg_set_string(const char *key, const char *name, const char *value) {
    win32_reg_set(key, name, 1 /* REG_SZ */, value, (uint32_t)strlen(value) + 1);
}
static const char *reg_key_of(uint32_t h) {
    return h >= 0x5000 && (h - 0x5000) / 4 < reg_nkeys ? reg_keys[(h - 0x5000) / 4] : "";
}
static void RegOpenKeyExA(X86 *c) {
    char path[160];
    const char *parent = reg_key_of(ARG(0)), *sub = ARG(1) ? gstr(ARG(1)) : "";
    snprintf(path, sizeof path, "%s%s%s", parent, *parent && *sub ? "\\" : "", sub);
    size_t n = strlen(path);
    int found = 0;
    for (unsigned k = 0; k < reg_nvalues && !found; k++)
        found = !strncasecmp(reg_values[k].key, path, n) && (!reg_values[k].key[n] || reg_values[k].key[n] == '\\');
    TRACE("RegOpenKeyExA \"%s\" -> %s", path, found ? "found" : "none");
    if (!found || reg_nkeys >= 32 || !ARG(4)) { RET(c, 5, 2); return; }
    snprintf(reg_keys[reg_nkeys], sizeof reg_keys[0], "%s", path);
    wr32(ARG(4), 0x5000 + 4 * reg_nkeys++);
    RET(c, 5, 0);
}
/* RegSetValueExA(key, name, reserved, type, data, size): kept for this run (the registry is not saved) */
static void RegSetValueExA(X86 *c) {
    win32_reg_set(reg_key_of(ARG(0)), ARG(1) ? gstr(ARG(1)) : "", ARG(3), M + ARG(4), ARG(5));
    TRACE("RegSetValueExA \"%s\" \"%s\" type %u size %u", reg_key_of(ARG(0)), ARG(1) ? gstr(ARG(1)) : "", ARG(3), ARG(5));
    RET(c, 6, 0);
}
/* RegQueryValueExA(key, name, reserved, *type, data, *size): ERROR_MORE_DATA (234) when the buffer is short */
static void RegQueryValueExA(X86 *c) {
    const char *key = reg_key_of(ARG(0)), *name = ARG(1) ? gstr(ARG(1)) : "";
    for (unsigned k = 0; k < reg_nvalues; k++) {
        RegValue *v = &reg_values[k];
        if (strcasecmp(v->key, key) || strcasecmp(v->name, name)) continue;
        TRACE("RegQueryValueExA \"%s\" \"%s\" -> found", key, name);
        if (ARG(3)) wr32(ARG(3), v->type);
        uint32_t room = ARG(5) ? rd32(ARG(5)) : 0;
        if (ARG(5)) wr32(ARG(5), v->size);
        if (ARG(4)) {
            if (room < v->size) { RET(c, 6, 234); return; }
            memcpy(M + ARG(4), v->data, v->size);
        }
        RET(c, 6, 0);
        return;
    }
    TRACE("RegQueryValueExA \"%s\" \"%s\" -> none", key, name);
    RET(c, 6, 2);
}
static void RegCloseKey(X86 *c) { RET(c, 1, 0); }
static void RegFlushKey(X86 *c) { RET(c, 1, 0); }
/* GetUserNameA (one game): "Player", never the Mac's account name */
static void GetUserNameA(X86 *c) {
    static const char name[] = "Player";
    uint32_t buf = ARG(0), size = ARG(1), n = size ? rd32(size) : 0;
    if (!buf || n < sizeof name) { if (size) wr32(size, sizeof name); win32_set_last_error(122); RET(c, 2, 0); return; }
    for (unsigned k = 0; k < sizeof name; k++) wr8(buf + k, (uint8_t)name[k]);
    wr32(size, sizeof name);
    RET(c, 2, 1);
}

/* ---- what later games add: the Windows version (98), error mode, SEH unwind (a no-op), DDE (fails), GUIDs */
static void GetVersionExA(X86 *c) {
    uint32_t v = ARG(0);
    if (rd32(v) >= 148) {           /* OSVERSIONINFOA: Windows 98, 4.10.1998, VER_PLATFORM_WIN32_WINDOWS */
        wr32(v + 4, 4); wr32(v + 8, 10); wr32(v + 12, 0x040a07ce); wr32(v + 16, 1);
        memset(M + v + 20, 0, 128);
    }
    RET(c, 1, 1);
}
static void SetErrorMode(X86 *c) { RET(c, 1, 0); }
static void RtlUnwind(X86 *c) { TRACE("RtlUnwind"); RET(c, 4, 0); }
static void FreeEnvironmentStringsA(X86 *c) { RET(c, 1, 1); }
static void PeekConsoleInputA(X86 *c) { if (ARG(3)) wr32(ARG(3), 0); RET(c, 4, 0); }
static void CoCreateGuid(X86 *c) {
    for (int k = 0; k < 16; k++) M[ARG(0) + k] = (uint8_t)arc4random();
    RET(c, 1, 0);
}
static void ShellExecuteA(X86 *c) { TRACE("ShellExecuteA \"%s\" (not run)", ARG(2) ? gstr(ARG(2)) : ""); RET(c, 6, 2); }
static void DdeInitializeA(X86 *c) { RET(c, 4, 0x4009 /* DMLERR_SYS_ERROR */); }
static void dde_zero1(X86 *c) { RET(c, 1, 0); }
static void dde_zero3(X86 *c) { RET(c, 3, 0); }
static void dde_zero4(X86 *c) { RET(c, 4, 0); }
static void dde_zero5(X86 *c) { RET(c, 5, 0); }
static void dde_zero8(X86 *c) { RET(c, 8, 0); }
static void GetWindowDC(X86 *c) { RET(c, 1, 0x4dc); }
static void SwapMouseButton(X86 *c) { RET(c, 1, 0); }
/* GetDeviceCaps: a 640 x 480 16-bit screen */
static void GetDeviceCaps(X86 *c) {
    uint32_t i = ARG(1), v = 0;
    switch (i) { case 8: v = 640; break; case 10: v = 480; break; case 12: v = 16; break; case 14: v = 1; break;
                 case 116: v = 60; break; }
    RET(c, 2, v);
}

/* ---- what later games add */
/* the performance counter: 1,193,182 Hz (the PC timer's rate) of the host's monotonic clock, the clock rdtsc counts */
static void QueryPerformanceFrequency(X86 *c) { wr32(ARG(0), 1193182u); wr32(ARG(0) + 4, 0); RET(c, 1, 1); }
static void QueryPerformanceCounter(X86 *c) {
    uint64_t ns = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    uint64_t t = ns / 1000000000ull * 1193182ull + ns % 1000000000ull * 1193182ull / 1000000000ull;
    wr32(ARG(0), (uint32_t)t); wr32(ARG(0) + 4, (uint32_t)(t >> 32));
    RET(c, 1, 1);
}
static void GetSystemTime(X86 *c) {
    uint32_t st = ARG(0);
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    gmtime_r(&ts.tv_sec, &tm);
    wr16(st + 0, (uint16_t)(tm.tm_year + 1900)); wr16(st + 2, (uint16_t)(tm.tm_mon + 1));
    wr16(st + 4, (uint16_t)tm.tm_wday); wr16(st + 6, (uint16_t)tm.tm_mday);
    wr16(st + 8, (uint16_t)tm.tm_hour); wr16(st + 10, (uint16_t)tm.tm_min);
    wr16(st + 12, (uint16_t)tm.tm_sec); wr16(st + 14, (uint16_t)(ts.tv_nsec / 1000000));
    RET(c, 1, 0);
}
/* CopyFileA(from, to, fail if it exists) */
static void CopyFileA(X86 *c) {
    char a[1200], b[1200];
    int ok = 0;
    if (win32_host_path(gstr(ARG(0)), a, sizeof a) && win32_host_path(gstr(ARG(1)), b, sizeof b) &&
        !(ARG(2) && access(b, F_OK) == 0)) {
        FILE *in = fopen(a, "rb"), *out = in ? fopen(b, "wb") : NULL;
        if (in && out) {
            char buf[65536];
            size_t n;
            ok = 1;
            while ((n = fread(buf, 1, sizeof buf, in)) > 0) if (fwrite(buf, 1, n, out) != n) ok = 0;
        }
        if (in) fclose(in);
        if (out) fclose(out);
    }
    TRACE("CopyFileA \"%s\" -> \"%s\": %d", gstr(ARG(0)), gstr(ARG(1)), ok);
    if (!ok) win32_set_last_error(2);
    RET(c, 3, ok);
}
/* GetShortPathNameA(long, short, size): the name as it is (the runtime's paths have no 8.3 form) */
static void GetShortPathNameA(X86 *c) {
    const char *n = gstr(ARG(0));
    uint32_t len = (uint32_t)strlen(n);
    if (ARG(2) > len) { memmove(M + ARG(1), n, len + 1); RET(c, 3, len); } else RET(c, 3, len + 1);
}
static void IsBadCodePtr(X86 *c) { RET(c, 1, ARG(0) == 0); }
static void FormatMessageA(X86 *c) { RET(c, 7, 0); }
static void DisableThreadLibraryCalls(X86 *c) { RET(c, 1, 1); }
static void OpenFileMappingA(X86 *c) { win32_set_last_error(2); RET(c, 3, 0); }   /* no other process shares one */
static void OpenSemaphoreA(X86 *c) { win32_set_last_error(2); RET(c, 3, 0); }
/* RegCreateKeyA(key, sub, *out) / RegOpenKeyA(key, sub, *out): the key opened (created) by name */
static void reg_open(X86 *c, int create) {
    char path[160];
    const char *parent = reg_key_of(ARG(0)), *sub = ARG(1) ? gstr(ARG(1)) : "";
    snprintf(path, sizeof path, "%s%s%s", parent, *parent && *sub ? "\\" : "", sub);
    size_t n = strlen(path);
    int found = create;
    for (unsigned k = 0; k < reg_nvalues && !found; k++)
        found = !strncasecmp(reg_values[k].key, path, n) && (!reg_values[k].key[n] || reg_values[k].key[n] == '\\');
    TRACE("Reg%sKeyA \"%s\" -> %s", create ? "Create" : "Open", path, found ? "found" : "none");
    if (!found || reg_nkeys >= 32 || !ARG(2)) { RET(c, 3, 2); return; }
    snprintf(reg_keys[reg_nkeys], sizeof reg_keys[0], "%s", path);
    wr32(ARG(2), 0x5000 + 4 * reg_nkeys++);
    RET(c, 3, 0);
}
static void IsDebuggerPresent(X86 *c) { RET(c, 0, 0); }
static void RegCreateKeyA(X86 *c) { reg_open(c, 1); }
static void RegOpenKeyA(X86 *c) { reg_open(c, 0); }

static const Win32Export exports[] = {
    {"kernel32.dll!InitializeCriticalSection", InitializeCriticalSection},
    {"kernel32.dll!DeleteCriticalSection", DeleteCriticalSection},
    {"kernel32.dll!EnterCriticalSection", EnterCriticalSection},
    {"kernel32.dll!LeaveCriticalSection", LeaveCriticalSection},
    {"kernel32.dll!VirtualAlloc", VirtualAlloc}, {"kernel32.dll!VirtualFree", VirtualFree},
    {"kernel32.dll!VirtualProtect", VirtualProtect}, {"kernel32.dll!VirtualQuery", VirtualQuery},
    {"kernel32.dll!GetSystemInfo", GetSystemInfo},
    {"kernel32.dll!CreateFileMappingA", CreateFileMappingA}, {"kernel32.dll!MapViewOfFile", MapViewOfFile},
    {"kernel32.dll!UnmapViewOfFile", UnmapViewOfFile},
    {"kernel32.dll!SetEndOfFile", SetEndOfFile}, {"kernel32.dll!FlushFileBuffers", FlushFileBuffers},
    {"kernel32.dll!MoveFileA", MoveFileA}, {"kernel32.dll!SetFileAttributesA", SetFileAttributesA},
    {"kernel32.dll!GetFullPathNameA", GetFullPathNameA},
    {"kernel32.dll!GetLogicalDrives", GetLogicalDrives}, {"kernel32.dll!GetLogicalDriveStringsA", GetLogicalDriveStringsA},
    {"kernel32.dll!GetVolumeInformationA", GetVolumeInformationA},
    {"kernel32.dll!GetWindowsDirectoryA", GetWindowsDirectoryA},
    {"kernel32.dll!GetACP", GetACP}, {"kernel32.dll!GetOEMCP", GetOEMCP}, {"kernel32.dll!GetCPInfo", GetCPInfo},
    {"kernel32.dll!MultiByteToWideChar", MultiByteToWideChar},
    {"kernel32.dll!WideCharToMultiByte", WideCharToMultiByte},
    {"kernel32.dll!GetCommandLineW", GetCommandLineW}, {"kernel32.dll!GetModuleFileNameW", GetModuleFileNameW},
    {"kernel32.dll!SetLastError", SetLastError},
    {"kernel32.dll!SetEnvironmentVariableA", SetEnvironmentVariableA},
    {"kernel32.dll!SetEnvironmentVariableW", SetEnvironmentVariableW},
    {"kernel32.dll!SetConsoleCtrlHandler", SetConsoleCtrlHandler},
    {"kernel32.dll!SetUnhandledExceptionFilter", SetUnhandledExceptionFilter},
    {"kernel32.dll!UnhandledExceptionFilter", UnhandledExceptionFilter},
    {"kernel32.dll!FreeLibrary", FreeLibrary}, {"kernel32.dll!GetCommProperties", GetCommProperties},
    {"user32.dll!SetWindowsHookExA", SetWindowsHookExA}, {"user32.dll!UnhookWindowsHookEx", UnhookWindowsHookEx},
    {"user32.dll!CallNextHookEx", CallNextHookEx}, {"user32.dll!PostThreadMessageA", PostThreadMessageA},
    {"user32.dll!FindWindowA", FindWindowA}, {"user32.dll!SetActiveWindow", SetActiveWindow},
    {"user32.dll!GetKeyboardType", GetKeyboardType}, {"user32.dll!CharUpperA", CharUpperA},
    {"user32.dll!CharUpperBuffA", CharUpperBuffA},
    {"advapi32.dll!RegOpenKeyExA", RegOpenKeyExA}, {"advapi32.dll!RegQueryValueExA", RegQueryValueExA},
    {"advapi32.dll!RegCloseKey", RegCloseKey}, {"advapi32.dll!RegSetValueExA", RegSetValueExA}, {"advapi32.dll!RegFlushKey", RegFlushKey},
    {"advapi32.dll!GetUserNameA", GetUserNameA},
    {"kernel32.dll!GetVersionExA", GetVersionExA}, {"kernel32.dll!SetErrorMode", SetErrorMode},
    {"kernel32.dll!RtlUnwind", RtlUnwind}, {"kernel32.dll!FreeEnvironmentStringsA", FreeEnvironmentStringsA},
    {"kernel32.dll!PeekConsoleInputA", PeekConsoleInputA},
    {"ole32.dll!CoCreateGuid", CoCreateGuid}, {"shell32.dll!ShellExecuteA", ShellExecuteA},
    {"user32.dll!DdeInitializeA", DdeInitializeA}, {"user32.dll!DdeUninitialize", dde_zero1},
    {"user32.dll!DdeGetLastError", dde_zero1}, {"user32.dll!DdeConnect", dde_zero4},
    {"user32.dll!DdeCreateStringHandleA", dde_zero3}, {"user32.dll!DdeQueryStringA", dde_zero5},
    {"user32.dll!DdeClientTransaction", dde_zero8},
    {"user32.dll!GetWindowDC", GetWindowDC}, {"user32.dll!SwapMouseButton", SwapMouseButton},
    {"gdi32.dll!GetDeviceCaps", GetDeviceCaps},
    {"ddraw.dll!DirectDrawEnumerateA", DirectDrawEnumerateA},
    {"dsetup.dll!DirectXSetupGetVersion", DirectXSetupGetVersion},
    {"kernel32.dll!QueryPerformanceFrequency", QueryPerformanceFrequency},
    {"kernel32.dll!QueryPerformanceCounter", QueryPerformanceCounter}, {"kernel32.dll!GetSystemTime", GetSystemTime},
    {"kernel32.dll!CopyFileA", CopyFileA}, {"kernel32.dll!GetShortPathNameA", GetShortPathNameA},
    {"kernel32.dll!IsBadCodePtr", IsBadCodePtr}, {"kernel32.dll!FormatMessageA", FormatMessageA},
    {"kernel32.dll!DisableThreadLibraryCalls", DisableThreadLibraryCalls},
    {"kernel32.dll!OpenFileMappingA", OpenFileMappingA}, {"kernel32.dll!OpenSemaphoreA", OpenSemaphoreA},
    {"kernel32.dll!IsDebuggerPresent", IsDebuggerPresent},
    {"advapi32.dll!RegCreateKeyA", RegCreateKeyA}, {"advapi32.dll!RegOpenKeyA", RegOpenKeyA},
    {NULL, NULL},
};

void win32_init_version(void);   /* version.c */
void win32_init_crt(void);       /* win9x_crt.c */
void win32_init_more(void) { win32_register(exports); win32_init_version(); win32_init_crt(); }
