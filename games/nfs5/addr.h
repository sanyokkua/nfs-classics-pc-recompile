/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS Porsche Unleashed: the game's addresses in the executable the installer supports (game.json "exe": Porsche.exe of
 * EA's patch 3.5, no copy protection). Hook functions are named by address (f_<address>, the original orig_f_<address>),
 * so they are declared through these macros. */
#ifndef NFS5_ADDR_H
#define NFS5_ADDR_H

#define NFS5_CAT_(a, b) a##b
#define NFS5_CAT(a, b) NFS5_CAT_(a, b)
#define HOOK(name) NFS5_CAT(f_, name)            /* void HOOK(A_X)(X86 *c) */
#define ORIG(name) NFS5_CAT(orig_f_, name)

#define A_RACE_STEP    00414ff0   /* the race loop body, once a frame */
#define A_WORLD_TICK   004a45d0   /* one world tick (64 a second) */
#define A_PERSPECTIVE  005391b0   /* a camera's perspective (thiscall: fov, aspect, near, far) */
#define A_RACE_SETUP   00413cf0   /* a race's set-up: copies the graphics flags (wide screen among them) for the race */
#define A_RACE         004152e0   /* a race: its set-up, then its frames (the loop at 0x41540e) until it ends */
#define A_FRAME_TOP    004b0fa0   /* called at the top of each race frame (from 0x41540e) and from 20 other places */
#define R_FRAME_TOP    0x415413u  /* its return address there */
#define A_CAR_SETUP    004eeda0   /* a car's set-up in a race's load (thiscall; rand() % 8 picks its livery) */
#define A_RAND         005a17c9   /* the C library's rand() (per thread) */
#define A_SRAND        005a17bc   /* srand() */
#define R_RACE_SRAND   0x418105u  /* the return address of a race load's srand(time()) */
#define A_RACE_PICTURE 004689c0   /* a race picture (thiscall, no stack arguments; from 0x415c7a unless the frame skips it) */
#define A_VIEW_FROM_CAMERA 004611a0   /* cdecl (view + 0x2c): the picture's main view from its camera (0x464f80) */
#define D_STEP 0x606ac4u          /* counts from a race's load */
#define D_CLOCK 0x6559e8u        /* the world tick's clocks: [+0] each tick, [+4] every 2nd, [+8] every 4th */
#define D_SAMPLES 0x5cc818u      /* the controls sampled in the race (every 4th tick) */
#define D_TARGET 0x606a9cu       /* the step pairs a race frame runs up to (2 x the samples) */
#define D_CARS 0x628cdcu   /* -> the cars' records (0x1244 bytes; position +0x330, orientation +0x364) */
#define D_NCARS 8u
#define D_VIEWS 0x628140u         /* -> the race's views: [+4] the main view (position +0x34, rotation +0x40, ...) */
#define D_CAMS 0x627e80u          /* each player's camera (0x108 bytes): +0 its car, +0xbc the camera mode (C key) */
#define D_DATA_LO 0x5cb000u       /* the data section and .bss */
#define D_DATA_HI 0x6c2000u
#define D_WIDE 0x657d5cu          /* the game's Graphics > wide screen (a letterbox), live flag */

#endif
