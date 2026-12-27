/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * More of kernel32/user32/winmm, first needed by a game and its MSVC-built renderer DLLs: process heaps (the
 * runtime's guest memory), the C runtime's start-up queries, string types / compare / case mapping (Windows 9x answers:
 * the W versions are not implemented, so the CRT takes its A paths), private profile (.ini) files, OpenFile, and the
 * multimedia mixer and MCI, which answer "no device". Written from the Win32 documentation. */
#include "win32.h"
#include "../host/host.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

enum { ERROR_FILE_NOT_FOUND = 2, ERROR_CALL_NOT_IMPLEMENTED = 120, ERROR_ENVVAR_NOT_FOUND = 203 };

/* ---- heaps: every heap is the runtime's guest memory (zeroed) */
static void HeapCreate(X86 *c) { RET(c, 3, 0x00140000u); }
static void GetProcessHeap(X86 *c) { RET(c, 0, 0x00140000u); }
static void HeapDestroy(X86 *c) { RET(c, 1, 1); }
static void HeapAlloc(X86 *c) { RET(c, 3, x86_alloc(ARG(2) ? ARG(2) : 1, 16)); }
static void HeapFree(X86 *c) { if (ARG(2)) x86_free(ARG(2)); RET(c, 3, 1); }
static void HeapSize(X86 *c) { RET(c, 3, x86_alloc_size(ARG(2))); }
static void HeapReAlloc(X86 *c) {
    uint32_t old = ARG(2), size = ARG(3), n = x86_alloc(size ? size : 1, 16), had = old ? x86_alloc_size(old) : 0;
    if (old) { memcpy(M + n, M + old, had < size ? had : size); x86_free(old); }
    RET(c, 4, n);
}

/* ---- the C runtime's start-up */
static void SetHandleCount(X86 *c) { RET(c, 1, ARG(0)); }
static void GetStartupInfoA(X86 *c) { memset(M + ARG(0), 0, 68); wr32(ARG(0), 68); RET(c, 1, 0); }
static void GetEnvironmentStringsW(X86 *c) { win32_set_last_error(ERROR_CALL_NOT_IMPLEMENTED); RET(c, 0, 0); }
static void FreeEnvironmentStringsW(X86 *c) { RET(c, 1, 1); }
static void GetEnvironmentVariableA(X86 *c) { win32_set_last_error(ERROR_ENVVAR_NOT_FOUND); RET(c, 3, 0); }
static void InterlockedIncrement(X86 *c) { uint32_t v = rd32(ARG(0)) + 1; wr32(ARG(0), v); RET(c, 1, v); }
static void InterlockedDecrement(X86 *c) { uint32_t v = rd32(ARG(0)) - 1; wr32(ARG(0), v); RET(c, 1, v); }
static void RaiseException(X86 *c) { x86_fatal("RaiseException %08x (return address %08x)", ARG(0), rd32(c->r[ESP])); }
static void TerminateProcess(X86 *c) {
    x86_log("[kernel32] TerminateProcess(%08x, %u)\n", ARG(0), ARG(1));
    if (ARG(0) == 0xffffffffu) host_quit((int)ARG(1));
    RET(c, 2, 1);
}
static void OpenMutexA(X86 *c) { win32_set_last_error(ERROR_FILE_NOT_FOUND); RET(c, 3, 0); }  /* no other copy runs */
static void CreateProcessA(X86 *c) {
    x86_log("[kernel32] CreateProcessA \"%s\" \"%s\": not started\n", ARG(0) ? gstr(ARG(0)) : "", ARG(1) ? gstr(ARG(1)) : "");
    win32_set_last_error(ERROR_FILE_NOT_FOUND);
    RET(c, 10, 0);
}
static void GetExitCodeProcess(X86 *c) { if (ARG(1)) wr32(ARG(1), 0); RET(c, 2, 1); }

/* ---- strings: C1 types, comparison and case mapping of the A versions (code page 1252 read as Latin-1) */
static uint16_t ctype1(unsigned char ch) {
    uint16_t t = 0;
    if (isupper(ch)) t |= 0x1;
    if (islower(ch)) t |= 0x2;
    if (isdigit(ch)) t |= 0x4;
    if (isspace(ch)) t |= 0x8;
    if (ispunct(ch)) t |= 0x10;
    if (iscntrl(ch)) t |= 0x20;
    if (ch == ' ' || ch == '\t') t |= 0x40;
    if (isxdigit(ch)) t |= 0x80;
    if (isalpha(ch)) t |= 0x100;
    return t;
}
static void GetStringTypeA(X86 *c) {      /* (lcid, type, src, n, out) */
    uint32_t src = ARG(2), out = ARG(4);
    int n = (int)ARG(3);
    if (n < 0) n = (int)strlen(gstr(src)) + 1;
    for (int k = 0; k < n; k++) wr16(out + 2 * k, ARG(1) == 1 ? ctype1(M[src + k]) : 0);
    RET(c, 5, 1);
}
static void GetStringTypeW(X86 *c) { win32_set_last_error(ERROR_CALL_NOT_IMPLEMENTED); RET(c, 4, 0); }
static void CompareStringA(X86 *c) {      /* (lcid, flags, s1, n1, s2, n2): 1 less, 2 equal, 3 greater */
    const char *a = gstr(ARG(2)), *b = gstr(ARG(4));
    int na = (int)ARG(3), nb = (int)ARG(5);
    if (na < 0) na = (int)strlen(a);
    if (nb < 0) nb = (int)strlen(b);
    int n = na < nb ? na : nb, r = (ARG(1) & 1) ? strncasecmp(a, b, (size_t)n) : strncmp(a, b, (size_t)n);
    if (!r) r = na - nb;
    RET(c, 6, r < 0 ? 1 : r > 0 ? 3 : 2);
}
static void CompareStringW(X86 *c) { win32_set_last_error(ERROR_CALL_NOT_IMPLEMENTED); RET(c, 6, 0); }
static void LCMapStringA(X86 *c) {        /* (lcid, flags, src, n, dst, dn): LCMAP_LOWERCASE 0x100, UPPERCASE 0x200 */
    uint32_t flags = ARG(1), src = ARG(2), dst = ARG(4), dn = ARG(5);
    int n = (int)ARG(3);
    if (n < 0) n = (int)strlen(gstr(src)) + 1;
    if (!dn) { RET(c, 6, (uint32_t)n); return; }
    if ((uint32_t)n > dn) { RET(c, 6, 0); return; }
    for (int k = 0; k < n; k++) {
        unsigned char ch = M[src + k];
        M[dst + k] = (uint8_t)(flags & 0x100 ? tolower(ch) : flags & 0x200 ? toupper(ch) : ch);
    }
    RET(c, 6, (uint32_t)n);
}
static void LCMapStringW(X86 *c) { win32_set_last_error(ERROR_CALL_NOT_IMPLEMENTED); RET(c, 6, 0); }

/* ---- private profiles (.ini): read from the file as the game sees it (save folder first, then the game folder);
 * a write rewrites the file in the save folder */
static FILE *ini_open(const char *file, const char *mode) {
    char path[1300];
    win32_host_path(file, path, sizeof path);
    return fopen(path, mode);
}
/* the value of key in section (NULL key: the keys of the section, NUL-separated), or -1 */
static int ini_get(const char *file, const char *sec, const char *key, char *out, int room) {
    FILE *f = ini_open(file, "rb");
    if (!f) return -1;
    char line[1024];
    int in = 0, n = 0, found = -1;
    while (fgets(line, sizeof line, f)) {
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        s[strcspn(s, "\r\n")] = 0;
        if (*s == '[') {
            char *e = strchr(s, ']');
            if (e) *e = 0;
            in = !strcasecmp(s + 1, sec);
            continue;
        }
        char *eq = strchr(s, '=');
        if (!in || !eq) continue;
        *eq = 0;
        for (char *e = eq - 1; e >= s && (*e == ' ' || *e == '\t'); e--) *e = 0;
        if (!key) {                                   /* list the keys */
            int l = (int)strlen(s);
            if (n + l + 2 <= room) { memcpy(out + n, s, (size_t)l + 1); n += l + 1; }
            found = n;
            continue;
        }
        if (strcasecmp(s, key)) continue;
        char *v = eq + 1;
        while (*v == ' ' || *v == '\t') v++;
        snprintf(out, (size_t)room, "%s", v);
        found = (int)strlen(out);
        break;
    }
    fclose(f);
    if (!key && found >= 0 && found < room) out[found] = 0;
    return found;
}
static void GetPrivateProfileStringA(X86 *c) {   /* (section, key, default, buf, size, file) */
    uint32_t buf = ARG(3), size = ARG(4);
    const char *file = gstr(ARG(5)), *sec = gstr(ARG(0)), *key = gstr(ARG(1)), *def = ARG(2) ? gstr(ARG(2)) : "";
    int n = size && sec ? ini_get(file, sec, key, (char *)M + buf, (int)size) : -1;
    if (n < 0 && size) { snprintf((char *)M + buf, size, "%s", def); n = (int)strlen((char *)M + buf); }
    TRACE("GetPrivateProfileStringA [%s] %s in %s -> \"%s\"", sec ? sec : "", key ? key : "*", file, n > 0 ? gstr(buf) : "");
    RET(c, 6, n < 0 ? 0 : (uint32_t)n);
}
/* the lines key=value of a section, each NUL-terminated, then one more NUL (a community patch reads thrash.ini's [ENV]) */
static void GetPrivateProfileSectionA(X86 *c) {  /* (section, buf, size, file) */
    uint32_t buf = ARG(1), size = ARG(2);
    const char *sec = gstr(ARG(0));
    int n = 0, in = 0;
    FILE *f = size >= 2 ? ini_open(gstr(ARG(3)), "rb") : NULL;
    char line[1024];
    while (f && fgets(line, sizeof line, f)) {
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        s[strcspn(s, "\r\n")] = 0;
        if (*s == '[') { char *e = strchr(s, ']'); if (e) *e = 0; in = !strcasecmp(s + 1, sec); continue; }
        if (!in || !*s || *s == ';') continue;
        int l = (int)strlen(s);
        if ((uint32_t)(n + l + 2) > size) break;
        memcpy(M + buf + n, s, (size_t)l + 1);
        n += l + 1;
    }
    if (f) fclose(f);
    if (size) M[buf + n] = 0;
    if (size >= 2 && n == 0) M[buf + 1] = 0;
    TRACE("GetPrivateProfileSectionA [%s] in %s -> %d bytes", sec, gstr(ARG(3)), n);
    RET(c, 4, (uint32_t)n);
}
/* the DLL search folder (a community patch: drivers\\<driver>): DLLs here are lifted modules, found by name */
static void SetDllDirectoryA(X86 *c) { TRACE("SetDllDirectoryA \"%s\"", ARG(0) ? gstr(ARG(0)) : ""); RET(c, 1, 1); }
/* one process, one CPU as far as the game knows */
static void SetProcessAffinityMask(X86 *c) { RET(c, 2, 1); }
/* starting another program: not here (ERROR_FILE_NOT_FOUND, a WinExec result <= 31 is a failure) */
static void WinExec(X86 *c) { TRACE("WinExec \"%s\" -> not run", gstr(ARG(0))); RET(c, 2, 2); }
static void GetPrivateProfileIntA(X86 *c) {      /* (section, key, default, file) */
    char v[64];
    int n = ini_get(gstr(ARG(3)), gstr(ARG(0)), gstr(ARG(1)), v, sizeof v);
    RET(c, 4, n < 0 ? ARG(2) : (uint32_t)strtol(v, NULL, 10));
}
static void WritePrivateProfileStringA(X86 *c) { /* (section, key, value, file): NULL key deletes the section, NULL value the key */
    const char *sec = gstr(ARG(0)), *key = gstr(ARG(1)), *val = gstr(ARG(2)), *file = gstr(ARG(3));
    if (!sec || !file) { RET(c, 4, 1); return; }
    char *old = NULL;
    size_t len = 0;
    FILE *f = ini_open(file, "rb");
    if (f) {
        fseek(f, 0, SEEK_END); len = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
        old = calloc(len + 1, 1);
        if (fread(old, 1, len, f) != len) len = 0;
        fclose(f);
    }
    /* the new text: every line kept but the key's (or the section's), the key written at the end of its section */
    size_t room = len + strlen(sec) + (key ? strlen(key) : 0) + (val ? strlen(val) : 0) + 16;
    char *out = calloc(room, 1), *o = out;
    int in = 0, done = !key || !val;
    for (char *p = old; p && *p;) {
        char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p + 1) : strlen(p);
        char line[1024];
        snprintf(line, sizeof line, "%.*s", (int)(l < sizeof line ? l : sizeof line - 1), p);
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        int drop = 0;
        if (*s == '[') {
            if (in && !done) { o += sprintf(o, "%s=%s\r\n", key, val); done = 1; }
            char *b = strchr(s, ']');
            in = b && (int)(b - s - 1) == (int)strlen(sec) && !strncasecmp(s + 1, sec, strlen(sec));
            drop = in && !key;
        } else if (in) {
            char *eq = strchr(s, '=');
            drop = !key || (eq && (size_t)(eq - s) >= strlen(key) && !strncasecmp(s, key, strlen(key)) &&
                            strspn(s + strlen(key), " \t") == (size_t)(eq - s) - strlen(key));
        }
        if (!drop) { memcpy(o, p, l); o += l; }
        p += l;
    }
    if (!done) {
        if (!in) o += sprintf(o, "%s[%s]\r\n", o > out && o[-1] != '\n' ? "\r\n" : "", sec);
        o += sprintf(o, "%s=%s\r\n", key, val);
    }
    /* write into the save folder (the game folder's copy stays as it is) */
    char path[1300], rel[1024];
    snprintf(rel, sizeof rel, "%s", file + (isalpha((unsigned char)file[0]) && file[1] == ':' ? 2 : 0));
    for (char *q = rel; *q; q++) if (*q == '\\') *q = '/';
    const char *base = strrchr(rel, '/') ? strrchr(rel, '/') + 1 : rel;
    snprintf(path, sizeof path, "%s/%s", win32_save_dir, base);
    if ((f = fopen(path, "wb"))) { fwrite(out, 1, (size_t)(o - out), f); fclose(f); }
    TRACE("WritePrivateProfileStringA [%s] %s=%s in %s", sec, key ? key : "-", val ? val : "-", path);
    free(old);
    free(out);
    RET(c, 4, f != NULL);
}
/* OpenFile(name, OFSTRUCT, style): only OF_EXIST (0x4000) answered: 1 when the file is there, else HFILE_ERROR */
static void OpenFile(X86 *c) {
    char path[1300];
    struct stat st;
    int ok = !stat(win32_host_path(gstr(ARG(0)), path, sizeof path), &st);
    TRACE("OpenFile \"%s\" style %x -> %s", gstr(ARG(0)), ARG(2), ok ? "there" : "missing");
    if (!(ARG(2) & 0x4000)) x86_log("[kernel32] OpenFile \"%s\" style %x: only OF_EXIST is answered\n", gstr(ARG(0)), ARG(2));
    if (!ok) win32_set_last_error(ERROR_FILE_NOT_FOUND);
    RET(c, 3, ok ? 1 : 0xffffffffu);
}

/* ---- user32 */
static void GetWindowThreadProcessId(X86 *c) { if (ARG(1)) wr32(ARG(1), 0x0f00); RET(c, 2, 0x0f04); }
static void LoadStringA(X86 *c) { if (ARG(3)) M[ARG(2)] = 0; RET(c, 4, 0); }   /* no string resources */
static void UnregisterClassA(X86 *c) { RET(c, 2, 1); }
/* no FDIV errata, no MMX or SSE (as x86_cpuid says) */
static void IsProcessorFeaturePresent(X86 *c) { RET(c, 1, 0); }
static void GetLastActivePopup(X86 *c) { RET(c, 1, ARG(0)); }   /* no popups: the window itself */

/* ---- winmm: no mixer. MCI: the CD drive ("cdaudio") with the game's data disc in it (one data track, nothing to
 * play): one game asks "status cdaudio ready" before it starts. Other devices do not exist. */
static void mixerGetNumDevs(X86 *c) { RET(c, 0, 0); }
static void mixer_nodriver3(X86 *c) { RET(c, 3, 6); }   /* MMSYSERR_NODRIVER */
static const char *mci_status(const char *what) {
    static const struct { const char *q, *a; } st[] = {
        {"ready", "true"}, {"media present", "true"}, {"number of tracks", "1"}, {"mode", "stopped"},
        {"current track", "1"}, {"type track", "other"},
    };
    for (size_t k = 0; k < sizeof st / sizeof st[0]; k++)
        if (!strncasecmp(what, st[k].q, strlen(st[k].q))) return st[k].a;
    return NULL;
}
static void mciSendStringA(X86 *c) {
    const char *cmd = gstr(ARG(0));
    char verb[16] = "", dev[16] = "";
    int n = 0;
    sscanf(cmd, "%15s %15s %n", verb, dev, &n);
    uint32_t r = 263;                                    /* MCIERR_INVALID_DEVICE_NAME */
    const char *out = "";
    if (!strcasecmp(dev, "cdaudio")) {
        if (!strcasecmp(verb, "status")) { out = mci_status(cmd + n); r = out ? 0 : 274; if (!out) out = ""; }   /* 274: MCIERR_UNSUPPORTED_FUNCTION */
        else if (!strcasecmp(verb, "play")) r = 274;
        else r = 0;                                      /* open, close, set, stop, seek */
    }
    if (ARG(1) && ARG(2)) snprintf(gstr(ARG(1)), ARG(2), "%s", out);
    TRACE("mciSendStringA \"%s\" -> %u \"%s\"", cmd, r, out);
    RET(c, 4, r);
}

/* ---- rasapi32: no dial-up connections or phone-book entries (one game asks before single player) */
static void RasEnumConnectionsA(X86 *c) { if (ARG(2)) wr32(ARG(2), 0); RET(c, 3, 0); }
static void RasEnumEntriesA(X86 *c) { if (ARG(4)) wr32(ARG(4), 0); RET(c, 5, 0); }
static void RasGetConnectStatusA(X86 *c) { RET(c, 2, 6); }        /* ERROR_INVALID_HANDLE */
static void RasGetProjectionInfoA(X86 *c) { RET(c, 4, 6); }
static void RasHangUpA(X86 *c) { RET(c, 1, 0); }
static void RasDialA(X86 *c) { if (ARG(5)) wr32(ARG(5), 0); RET(c, 6, 623); }   /* ERROR_CANNOT_FIND_PHONEBOOK_ENTRY */

/* ---- tapi32: no modem lines */
static void lineInitialize(X86 *c) { if (ARG(0)) wr32(ARG(0), 1); if (ARG(4)) wr32(ARG(4), 0); RET(c, 5, 0); }
static void lineShutdown(X86 *c) { RET(c, 1, 0); }

static const Win32Export exports[] = {
    {"tapi32.dll!lineInitialize", lineInitialize}, {"tapi32.dll!lineShutdown", lineShutdown},
    {"rasapi32.dll!RasEnumConnectionsA", RasEnumConnectionsA}, {"rasapi32.dll!RasEnumEntriesA", RasEnumEntriesA},
    {"rasapi32.dll!RasGetConnectStatusA", RasGetConnectStatusA}, {"rasapi32.dll!RasGetProjectionInfoA", RasGetProjectionInfoA},
    {"rasapi32.dll!RasHangUpA", RasHangUpA}, {"rasapi32.dll!RasDialA", RasDialA},
    {"kernel32.dll!HeapCreate", HeapCreate}, {"kernel32.dll!GetProcessHeap", GetProcessHeap}, {"kernel32.dll!HeapDestroy", HeapDestroy},
    {"kernel32.dll!HeapAlloc", HeapAlloc}, {"kernel32.dll!HeapFree", HeapFree},
    {"kernel32.dll!HeapReAlloc", HeapReAlloc}, {"kernel32.dll!HeapSize", HeapSize},
    {"kernel32.dll!SetHandleCount", SetHandleCount}, {"kernel32.dll!GetStartupInfoA", GetStartupInfoA},
    {"kernel32.dll!GetEnvironmentStringsW", GetEnvironmentStringsW},
    {"kernel32.dll!FreeEnvironmentStringsW", FreeEnvironmentStringsW},
    {"kernel32.dll!GetEnvironmentVariableA", GetEnvironmentVariableA},
    {"kernel32.dll!InterlockedIncrement", InterlockedIncrement},
    {"kernel32.dll!InterlockedDecrement", InterlockedDecrement},
    {"kernel32.dll!RaiseException", RaiseException}, {"kernel32.dll!TerminateProcess", TerminateProcess},
    {"kernel32.dll!OpenMutexA", OpenMutexA}, {"kernel32.dll!CreateProcessA", CreateProcessA},
    {"kernel32.dll!GetExitCodeProcess", GetExitCodeProcess},
    {"kernel32.dll!GetStringTypeA", GetStringTypeA}, {"kernel32.dll!GetStringTypeW", GetStringTypeW},
    {"kernel32.dll!CompareStringA", CompareStringA}, {"kernel32.dll!CompareStringW", CompareStringW},
    {"kernel32.dll!LCMapStringA", LCMapStringA}, {"kernel32.dll!LCMapStringW", LCMapStringW},
    {"kernel32.dll!GetPrivateProfileStringA", GetPrivateProfileStringA},
    {"kernel32.dll!GetPrivateProfileIntA", GetPrivateProfileIntA},
    {"kernel32.dll!GetPrivateProfileSectionA", GetPrivateProfileSectionA},
    {"kernel32.dll!SetProcessAffinityMask", SetProcessAffinityMask}, {"kernel32.dll!SetDllDirectoryA", SetDllDirectoryA}, {"kernel32.dll!WinExec", WinExec},
    {"kernel32.dll!WritePrivateProfileStringA", WritePrivateProfileStringA},
    {"kernel32.dll!OpenFile", OpenFile},
    {"user32.dll!GetWindowThreadProcessId", GetWindowThreadProcessId}, {"user32.dll!LoadStringA", LoadStringA},
    {"user32.dll!UnregisterClassA", UnregisterClassA},
    {"winmm.dll!mixerGetNumDevs", mixerGetNumDevs}, {"winmm.dll!mixerGetLineInfoA", mixer_nodriver3},
    {"winmm.dll!mixerGetLineControlsA", mixer_nodriver3}, {"winmm.dll!mixerGetControlDetailsA", mixer_nodriver3},
    {"winmm.dll!mixerSetControlDetails", mixer_nodriver3}, {"winmm.dll!mciSendStringA", mciSendStringA},
    {"user32.dll!GetLastActivePopup", GetLastActivePopup}, {"kernel32.dll!IsProcessorFeaturePresent", IsProcessorFeaturePresent},
    {NULL, NULL},
};

void win32_init_crt(void) { win32_register(exports); }
