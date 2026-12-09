/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS4: the game's addresses in the executable the installer supports, nfs4.exe of VEG's Modern Patch (relinked 2016,
 * no copy protection). The port was first made on the retail CD's executable; nfs4.exe has the same functions at
 * other addresses. They were found by matching each function's bytes (relocated and branch operands masked), and the
 * data by the relocations at the same places in the matched functions; every hooked function below is the same code in
 * both (masked compare), and each data address was read from the matched hooked function itself. Addresses quoted in
 * comments elsewhere in games/nfs4/ may be the retail executable's. Hook functions are named by address
 * (f_<address>, the original orig_f_<address>), so they are declared through these macros. */
#ifndef NFS4_ADDR_H
#define NFS4_ADDR_H

#define NFS4_CAT_(a, b) a##b
#define NFS4_CAT(a, b) NFS4_CAT_(a, b)
#define HOOK(name) NFS4_CAT(f_, name)            /* void HOOK(A_X)(X86 *c) */
#define ORIG(name) NFS4_CAT(orig_f_, name)

/* functions (0x-less, 8 digits: the lifter's names) */
#define A_RACE_LOOP      0051c6d0
#define A_SAMPLE_INPUT   004df090
#define A_RACE_STEP      0051bbe0
#define A_VIEW_RECTS     00519890
#define A_LETTERBOX_OPEN 005197d0
#define A_LETTERBOX_BARS 00519bc0
#define A_VIEW_ZOOM      00519c50
#define A_CAMERA_FOV     00539e10
#define A_PROJECTION     00453f10
#define A_CLIP           00453e60
#define A_VIEW_3D        00510e30
#define A_VIEW_CAMERA    004cd4a0       /* a view's camera for this picture (eax: the view), at the start of its 3D part */
#define A_HUD            004cf3c0
#define A_DEFAULT_CTRLS  004e0360
/* data */
#define D_TICK        0x81a9b8u
#define D_STEP        0x853b5cu
#define D_CARS        0x661a88u
#define D_VIEW        0x828fe8u         /* the view a race view's 3D part draws with: position +8, matrix +0x14, transposed +0x44 */
#define D_GFX         0x7c3d1cu     /* the graphics settings block */
#define D_GFX_MENU    0x728ab8u     /* the menus' copy of it */
#define D_WIDE        0x7c3d5cu
#define D_SPLIT       0x7c4becu
#define D_CONFIG      0x7c3c04u     /* config.dat's first byte */
#define D_CENTRE_X    0x680f98u
#define D_P1_CONTROLS 0x7c4724u
#define A_RACE_PICTURE   005113e0
#define D_STEPS_RUN   0x853b34u
#define D_STEP_TICK   0x5bf268u
#define D_DATA_LO     0x591000u
#define D_DATA_HI     0xa1f000u
#define A_RACE_MODE      00487840       /* the race's video mode: the THRASH mode number of the Screen Size setting */
#define A_MODE_FIND      0051a530       /* the THRASH mode for a width and depth: needs 2 + Triple Buffer colour buffers */
#define D_MODE_LIST   0x727524u         /* the Screen Size list: count, then 0x114-byte entries (first word: mode number) */
#define D_THRASH_ABOUT 0x9e801cu    /* -> VOODOO2A's THRASH_about (GetProcAddress) */
#endif
