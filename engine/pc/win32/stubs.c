/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 sanyokkua and contributors
 * Stubs for what the game imports but a port does not need yet: the I-Force force-feedback library (iforce.dll),
 * Winsock (wsock32.dll, by ordinal) and DirectPlay (dplay.dll, by ordinal). Network play is out of scope.
 *
 * iforce.dll: the I-Force 1.0 SDK functions are cdecl. _InitStick reports no device (returns 0), so the game runs
 * without force feedback; every other call returns 0. Later, rumble can map to host_rumble().
 *
 * wsock32.dll ordinals (stdcall): #2 bind(3 args) #3 closesocket(1) #6 getsockname(3) #9 htons(1) #12 ioctlsocket(3)
 * #17 recvfrom(6) #18 select(5) #20 sendto(6) #21 setsockopt(5) #23 socket(3) #111 WSAGetLastError(0)
 * #115 WSAStartup(2) #116 WSACleanup(0); one game also: #1 accept(3) #4 connect(3) #10 inet_addr(1) #11 inet_ntoa(1)
 * #13 listen(2) #15 ntohs(1) #16 recv(4) #19 send(4) #22 shutdown(2) #52 gethostbyname(1) #57 gethostname(2)
 * #151 __WSAFDIsSet(2).
 * dplay.dll: #1 DirectPlayCreate(3), #2 DirectPlayEnumerate(2). */
#include "win32.h"

/* ---- iforce.dll */
static void if_zero(X86 *c) { TRACE("iforce call"); RET_CDECL(c, 0); }
static void if_InitStick(X86 *c) { TRACE("iforce _InitStick (no device)"); RET_CDECL(c, 0); }

/* ---- wsock32.dll */
#define SOCKET_ERROR 0xFFFFFFFFu
#define WSAENETDOWN 10050u
#define WSANOTINITIALISED 10093u
#define WSASYSNOTREADY 10091u
static uint32_t wsa_error;

static uint32_t ws_fail(uint32_t v) { wsa_error = WSANOTINITIALISED; return v; }
static void ws_bind(X86 *c) { TRACE("wsock32 bind"); RET(c, 3, ws_fail(SOCKET_ERROR)); }
static void ws_closesocket(X86 *c) { TRACE("wsock32 closesocket"); RET(c, 1, ws_fail(SOCKET_ERROR)); }
static void ws_getsockname(X86 *c) { TRACE("wsock32 getsockname"); RET(c, 3, ws_fail(SOCKET_ERROR)); }
static void ws_htons(X86 *c) { uint32_t v = ARG(0) & 0xFFFF; TRACE("wsock32 htons %x", v); RET(c, 1, (v >> 8) | ((v & 0xFF) << 8)); }
static void ws_ioctlsocket(X86 *c) { TRACE("wsock32 ioctlsocket"); RET(c, 3, ws_fail(SOCKET_ERROR)); }
static void ws_recvfrom(X86 *c) { TRACE("wsock32 recvfrom"); RET(c, 6, ws_fail(SOCKET_ERROR)); }
static void ws_select(X86 *c) { TRACE("wsock32 select"); RET(c, 5, ws_fail(SOCKET_ERROR)); }
static void ws_sendto(X86 *c) { TRACE("wsock32 sendto"); RET(c, 6, ws_fail(SOCKET_ERROR)); }
static void ws_setsockopt(X86 *c) { TRACE("wsock32 setsockopt"); RET(c, 5, ws_fail(SOCKET_ERROR)); }
static void ws_socket(X86 *c) { TRACE("wsock32 socket"); RET(c, 3, ws_fail(SOCKET_ERROR)); }   /* INVALID_SOCKET */
static void ws_fail1(X86 *c) { RET(c, 1, ws_fail(0)); }            /* inet_ntoa, gethostbyname: NULL */
static void ws_fail2(X86 *c) { RET(c, 2, ws_fail(SOCKET_ERROR)); }
static void ws_fail3(X86 *c) { RET(c, 3, ws_fail(SOCKET_ERROR)); }
static void ws_fail4(X86 *c) { RET(c, 4, ws_fail(SOCKET_ERROR)); }
static void ws_inet_addr(X86 *c) { RET(c, 1, 0xffffffffu); }        /* INADDR_NONE */
static void ws_WSAFDIsSet(X86 *c) { RET(c, 2, 0); }
static void ws_WSAGetLastError(X86 *c) { TRACE("wsock32 WSAGetLastError"); RET(c, 0, wsa_error); }
static void ws_WSAStartup(X86 *c) { TRACE("wsock32 WSAStartup"); wsa_error = WSASYSNOTREADY; RET(c, 2, WSASYSNOTREADY); }
static void ws_WSACleanup(X86 *c) { TRACE("wsock32 WSACleanup"); wsa_error = WSANOTINITIALISED; RET(c, 0, SOCKET_ERROR); }

static void ws_htonl(X86 *c) { RET(c, 1, __builtin_bswap32(ARG(0))); }
static void ws_fail5(X86 *c) { RET(c, 5, ws_fail(SOCKET_ERROR)); }

/* ---- mrbupd.dll (EA's online updater, one game; cdecl): never an update, nothing to repair */
static void mrb_zero(X86 *c) { TRACE("mrbupd call: no update"); RET_CDECL(c, 0); }

/* ---- dsound.dll #6 DirectSoundCaptureCreate(guid, *capture, outer): no capture device */
static void ds_CaptureCreate(X86 *c) { if (ARG(1)) wr32(ARG(1), 0); RET(c, 3, DSERR_NODRIVER); }

/* ---- gimme.dll!ConvertFile(a, b, c) (cdecl; one game loads it with LoadLibraryA): not converted */
static void gimme_ConvertFile(X86 *c) {
    x86_log("[stubs] gimme.dll ConvertFile %08x %08x %08x: not converted\n", ARG(0), ARG(1), ARG(2));
    RET_CDECL(c, 0);
}

/* ---- dplay.dll */
#define DPERR_UNAVAILABLE 0x8877001Eu
static void dp_Create(X86 *c) {
    TRACE("dplay DirectPlayCreate");
    if (ARG(1)) wr32(ARG(1), 0);
    RET(c, 3, DPERR_UNAVAILABLE);
}
static void dp_Enumerate(X86 *c) { TRACE("dplay DirectPlayEnumerate"); RET(c, 2, 0); }   /* no providers: callback never called */

void win32_init_stubs(void) {
    static const Win32Export exports[] = {
        {"iforce.dll!_Buffeting", if_zero}, {"iforce.dll!_ClearForces", if_zero}, {"iforce.dll!_CloseStick", if_zero},
        {"iforce.dll!_DisableForces", if_zero}, {"iforce.dll!_Echo", if_zero}, {"iforce.dll!_EnableForces", if_zero},
        {"iforce.dll!_InitStick", if_InitStick}, {"iforce.dll!_Jolt", if_zero},
        {"iforce.dll!_SetJoystickPort", if_zero}, {"iforce.dll!_XVibrationClear", if_zero},
        {"iforce.dll!_XVibration", if_zero}, {"iforce.dll!_XYVectorForce", if_zero},
        {"iforce.dll!_YVibrationClear", if_zero}, {"iforce.dll!_YVibration", if_zero},
        {"wsock32.dll!#2", ws_bind}, {"wsock32.dll!#3", ws_closesocket}, {"wsock32.dll!#6", ws_getsockname},
        {"wsock32.dll!#9", ws_htons}, {"wsock32.dll!#12", ws_ioctlsocket}, {"wsock32.dll!#17", ws_recvfrom},
        {"wsock32.dll!#18", ws_select}, {"wsock32.dll!#20", ws_sendto}, {"wsock32.dll!#21", ws_setsockopt},
        {"wsock32.dll!#23", ws_socket}, {"wsock32.dll!#111", ws_WSAGetLastError},
        {"wsock32.dll!#1", ws_fail3}, {"wsock32.dll!#4", ws_fail3}, {"wsock32.dll!#10", ws_inet_addr},
        {"wsock32.dll!#11", ws_fail1}, {"wsock32.dll!#13", ws_fail2}, {"wsock32.dll!#15", ws_htons},
        {"wsock32.dll!#16", ws_fail4}, {"wsock32.dll!#19", ws_fail4}, {"wsock32.dll!#22", ws_fail2},
        {"wsock32.dll!#52", ws_fail1}, {"wsock32.dll!#57", ws_fail2}, {"wsock32.dll!#151", ws_WSAFDIsSet},
        {"wsock32.dll!#115", ws_WSAStartup}, {"wsock32.dll!#116", ws_WSACleanup},
        {"wsock32.dll!#7", ws_fail5}, {"wsock32.dll!#8", ws_htonl},
        {"mrbupd.dll!mrbInitUpdate", mrb_zero}, {"mrbupd.dll!mrbIsPrepareNeeded", mrb_zero},
        {"mrbupd.dll!mrbIsRepairNeeded", mrb_zero}, {"mrbupd.dll!mrbIsUpdateAvailable", mrb_zero},
        {"mrbupd.dll!mrbTermUpdate", mrb_zero}, {"dsound.dll!#6", ds_CaptureCreate},
        {"gimme.dll!ConvertFile", gimme_ConvertFile},
        {"dplay.dll!#1", dp_Create}, {"dplay.dll!#2", dp_Enumerate},
        {0, 0},
    };
    win32_register(exports);
}
