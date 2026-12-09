/* SPDX-License-Identifier: GPL-3.0-or-later
 * NFS SE (Windows): the race's view distance. The game draws the track [0x504220] slices ahead (a slice is 4 track
 * nodes); 28 at most, set at the race start from the game's detail option and stepped by F3 (28 / 14 / 9). The lifter
 * patches in hooks.txt raise the most to 44 and give the arrays that grow with it room in guest memory: the track
 * vertex arrays (515 vertices each), the scenery arrays and their limit (180 objects: past it the game drops all
 * scenery), the road-detail table (0x4bba64: 32 dwords a road class, distances 0-27 filled) and the texture level by
 * distance (0x4c2f20, 32 bytes). Here: those two tables are copied once into their bigger places, the distances past 27
 * taking the value of 27 (the far road); and with the overlay's "View distance" Original the slices stay 28 at most, as
 * the game has them. Only drawing: the simulation never reads these. Applies at the next race (or F3). */
#include "../../runtime/win32/win32.h"
#include "../../runtime/host/host.h"

#include <stdlib.h>

void orig_f_0043f540(X86 *c);

enum {
    G_DISTANCE = 0x504220, G_LOADED_A = 0x504218, G_LOADED_B = 0x50421c, G_RELOAD = 0x4f8058,
    ROAD_OLD = 0x4bba64, ROAD_NEW = 0x18060000,   /* 256 road classes x 64 distances, dwords (hooks.txt) */
    TEX_OLD = 0x4c2f20, TEX_NEW = 0x18070000,     /* 64 distances, bytes (hooks.txt) */
    FAR_OLD = 28, FAR_NEW = 44,
};

static volatile int want_long;

static void copy_tables(void) {
    static int done;
    if (done) return;
    done = 1;
    for (uint32_t c = 0; c < 256; c++)
        for (uint32_t d = 0; d < 64; d++)
            wr32(ROAD_NEW + 4 * (c * 64 + d), rd32(ROAD_OLD + 128 * c + 4 * (d < FAR_OLD ? d : FAR_OLD - 1)));
    for (uint32_t d = 0; d < 64; d++) wr8(TEX_NEW + d, rd8(TEX_OLD + (d < FAR_OLD ? d : FAR_OLD - 1)));
}

/* 0x43f540(eax = view): loads the slices in view, [0x504220] of them, before the frame is projected and drawn */
void f_0043f540(X86 *c) {
    copy_tables();
    if (!want_long && (int32_t)rd32(G_DISTANCE) > FAR_OLD) {
        wr32(G_DISTANCE, FAR_OLD);
        wr32(G_LOADED_A, 0xffffffffu);            /* as 0x43f51c: the slices are loaded again */
        wr32(G_LOADED_B, 0xffffffffu);
        wr8(G_RELOAD, rd8(G_RELOAD) | 1);
    }
    orig_f_0043f540(c);
}

static const char *const dist_choices[] = { "Original", "Long" };
static const char *const dist_values[] = { "original", "long" };
static void apply_distance(int choice, int at_start) {
    if (at_start && getenv("NFSPC_NFS1_FAR")) return;
    want_long = choice == 1;
}

void nfs1_distance_setup(void) {
    if (getenv("NFSPC_NFS1_FAR")) want_long = atoi(getenv("NFSPC_NFS1_FAR")) != 0;
    static const OverlayOption row = {
        .page = "Graphics", .label = "View distance",
        .help = "Long draws the track and scenery 44 slices ahead instead of 28 (about 1.6 times as far) at the game's "
                "far view (F3). Only the picture changes.",
        .where = "Races, from the next race or F3.",
        .choices = dist_choices, .n = 2, .def = 0, .key = "view_distance", .values = dist_values,
        .apply = apply_distance };
    host_add_option(&row);
}
