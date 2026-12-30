/* SPDX-License-Identifier: MIT
 * NFS SE (Windows): the race's view distance. The game draws the track [0x504220] slices ahead (a slice is 4 track
 * nodes); 28 at most, set at the race start from the game's detail option and stepped by F3 (28 / 14 / 9). The lifter
 * patches in hooks.txt raise the most to 44 and give the arrays that grow with it room in guest memory: the track
 * vertex arrays (515 vertices each), the scenery arrays and their limit (180 objects: past it the game drops all
 * scenery), the road-detail table (0x4bba64: 32 dwords a road class, distances 0-27 filled) and the texture level by
 * distance (0x4c2f20, 32 bytes). Here: those two tables are copied once into their bigger places, the distances past 27
 * taking the value of 27 (the far road); and with the overlay's "View distance" Original the slices stay 28 at most, as
 * the game has them. An open road ends 45 slices behind its finish line, less than the loader's 46 ahead: slices past
 * the end are neither loaded (the game waits for ever for one that is not in the file) nor drawn. Only drawing: the
 * simulation never reads these. Applies at the next race (or F3). */
#include "win32/win32.h"
#include "host/host.h"

#include <stdlib.h>

void orig_f_0043f540(X86 *c);
void orig_f_0043e244(X86 *c);

enum {
    G_DISTANCE = 0x504220, G_LOADED_A = 0x504218, G_LOADED_B = 0x50421c, G_RELOAD = 0x4f8058,
    G_CIRCUIT = 0x504200, G_TRACK = 0x5041fc,     /* 1: a circuit; the track file's header, its slice count at +6 */
    VIEW_NODE = 0x38, FAR_MIN = 8,                /* the view's track node; the least slices the game itself draws */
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

/* the slices of an open road; a circuit has no end */
static int32_t road_slices(void) { return rd32(G_CIRCUIT) ? INT32_MAX : rd16(rd32(G_TRACK) + 6); }

/* 0x43e244(eax = slice): unpacks one slice of the track file. Past the road's end it does nothing, as the game itself
 * does before the road's start. */
void f_0043e244(X86 *c) {
    if ((int32_t)c->r[EAX] >= road_slices()) {
        c->r[EAX] = 0;
        c->r[ESP] += 4;                               /* the return address, as the original ret pops it */
        return;
    }
    orig_f_0043e244(c);
}

/* Near the road's end only the slices that are left are drawn (the last one drawn is view + distance + 1). The
 * distance comes back when the view does (a replay). */
static void end_of_road(uint32_t view) {
    static int32_t full, cut = -1;
    int32_t far = (int32_t)rd32(G_DISTANCE);
    if (far == cut) far = full;
    int32_t left = road_slices() - 2 - (int32_t)rd32(view + VIEW_NODE) / 4;
    if (left < FAR_MIN) left = FAR_MIN;
    full = far;
    cut = far > left ? left : -1;
    wr32(G_DISTANCE, (uint32_t)(cut >= 0 ? cut : far));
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
    end_of_road(c->r[EAX]);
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
    static const OverlayRow row = {
        .section = OV_GRAPHICS, .group = "Races", .label = "View Distance",
        .what = "Long draws the track and scenery about 1.6 times as far, at the game's far view (F3).",
        .see = "Races, from the next race or F3.", .risk = "None known; only the picture changes.",
        .choices = dist_choices, .n = 2, .def = 0, .key = PC_VAR("VIEW_DISTANCE"), .values = dist_values,
        .apply = apply_distance };
    host_add_row(&row);
}
