/* SPDX-License-Identifier: GPL-3.0-or-later
 * glide2x.dll and glide3x.dll: the API (stdcall exports "_grName@N"), state, texture memory and the per-frame display
 * list. See glide.h. Glide 3 (NFS High Stakes) shares everything with Glide 2; it differs in the LOD and aspect
 * encodings, vertex layouts (grVertexLayout), queries (grGet) and a few signatures (the "Glide 3" section). Environment (tests): NFSPC_GLIDE_TRACE=1 (state calls), 2 (every call). */
#include "glide_int.h"
#include "../win32/win32.h"
#include "../host/host.h"

#include <math.h>
#include <pthread.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

#define GTRACE(...) do { if (gtrace) x86_log("[glide] " __VA_ARGS__); } while (0)
static int gtrace;
static int callers_frame = -1, frame_no;     /* NFSPC_GLIDE_CALLERS (see note_caller) */
static uint32_t code_lo = 0x401000, code_hi = 0x534000;
static void print_callers(void);

int (*glide_swap_hook)(void);
int (*glide_frame_check)(void);
int glide_hide;
int glide_pace;
GlideStats glide_stats;

/* ---- the window, the framebuffer and the mapping from game pixels */
static int game_w = 640, game_h = 480, origin_lower;
static int want_w, want_h;
static GTarget tgt;
static uint32_t *shown;                 /* the last presented frame */
static int shown_w, shown_h;
static int color_fmt;                   /* GrColorFormat_t: 0 ARGB, 1 ABGR, 2 RGBA, 3 BGRA */
static float gamma_value = 1.0f;

void glide_set_size(int w, int h) { want_w = w; want_h = h; }

/* shift of perspective vertices (1/w != 1) in game pixels: a game layer that moves its 3D view's centre */
static float x_bias;
void glide_set_x_bias(float b) { x_bias = b; }
static float x_scale = 1;
void glide_set_x_scale(float s) { x_scale = s; }

static void wait_idle(void);
static void clip_to_target(void);

static void setup_target(void) {
    int w = want_w > 0 ? want_w : game_w, h = want_h > 0 ? want_h : game_h;
    if (w != tgt.w || h != tgt.h) {
        wait_idle();
        free(tgt.color);
        free(tgt.depth);
        tgt.w = w;
        tgt.h = h;
        tgt.color = calloc((size_t)w * h, 4);
        tgt.depth = calloc((size_t)w * h, 4);
        x86_log("[glide] framebuffer %d x %d for the game's %d x %d\n", w, h, game_w, game_h);
    }
    tgt.sy = (float)h / game_h;
    tgt.sx = tgt.sy;
    tgt.ox = (w - game_w * tgt.sx) * 0.5f;
    clip_to_target();       /* a clip window set before a resize (NFS4 menus set it once) follows the new size */
}

void glide_game_extent(float *x0, float *x1) {
    *x0 = -tgt.ox / tgt.sx;
    *x1 = (tgt.w - tgt.ox) / tgt.sx;
}

const uint32_t *glide_frame(int *w, int *h) { *w = shown_w; *h = shown_h; return shown; }

/* a GrColor_t in the window's colour format -> R | G << 8 | B << 16 | A << 24 */
static uint32_t to_rgba(uint32_t c) {
    uint32_t a, r, g, b;
    switch (color_fmt) {
    case 1: a = c >> 24; b = c >> 16 & 255; g = c >> 8 & 255; r = c & 255; break;       /* ABGR */
    case 2: r = c >> 24; g = c >> 16 & 255; b = c >> 8 & 255; a = c & 255; break;       /* RGBA */
    case 3: b = c >> 24; g = c >> 16 & 255; r = c >> 8 & 255; a = c & 255; break;       /* BGRA */
    default: a = c >> 24; r = c >> 16 & 255; g = c >> 8 & 255; b = c & 255; break;      /* ARGB */
    }
    return r | g << 8 | b << 16 | a << 24;
}

/* ---- state and the display list */
static GState cur;
static int dirty = 1;
static GList list;
static float fog_tables[256][64];       /* the frame's fog tables (a new one per grFogTable call) */
static unsigned nfog;

static uint32_t state_index(void) {
    if (dirty || !list.nstates) {
        if (list.nstates == list.capstates) {
            list.capstates = list.capstates ? list.capstates * 2 : 256;
            list.states = realloc(list.states, list.capstates * sizeof *list.states);
        }
        list.states[list.nstates++] = cur;
        dirty = 0;
    }
    return list.nstates - 1;
}

/* The LFB copy (lfb_buf) still holds the picture: since its last readback only the game's own 565 writes through
 * grLfbLock went into the frame. A lock then skips the readback, a GPU round trip of up to two refreshes (NFS5's
 * movies lock the front buffer twice a picture, and the waits made them drop pictures). */
static int lfb_mirror, mirror_buffer, mirror_w, mirror_h;

static GOp *new_op(int kind) {
    if (kind != OP_LFB) lfb_mirror = 0;
    if (list.nops == list.capops) {
        list.capops = list.capops ? list.capops * 2 : 4096;
        list.ops = realloc(list.ops, list.capops * sizeof *list.ops);
    }
    GOp *o = &list.ops[list.nops++];
    memset(o, 0, sizeof *o);
    o->kind = (uint8_t)kind;
    return o;
}

/* the game's clip window (game pixels), kept so a resize maps it again */
static uint32_t game_clip[4] = { 0, 0, 0xffffffffu, 0xffffffffu };
static void set_clip_full(void) {
    game_clip[0] = game_clip[1] = 0; game_clip[2] = game_clip[3] = 0xffffffffu;
    cur.clip[0] = 0; cur.clip[1] = 0; cur.clip[2] = tgt.w; cur.clip[3] = tgt.h;
}

/* ---- textures: the game's texture memory and decoded textures */
#define TMEM_SIZE (4u << 20)
static uint8_t tmem[TMEM_SIZE];
static uint32_t palette[256];           /* R | G << 8 | B << 16 | 0xff << 24 */
static uint64_t pal_id = 1;
/* decoded textures by start address (hash buckets: a race selects thousands a frame) */
#define TEX_BUCKETS 1024
static GTex *tex_cache[TEX_BUCKETS];
static unsigned tex_bucket(uint32_t start) { return (start >> 3) * 2654435761u >> 22; }
static GTex *retired;                   /* replaced textures, freed at the end of the frame */
static uint32_t src_start, src_fmt, src_small, src_large, src_aspect;
static int src_set;

static int lod_size(int lod) { return 256 >> lod; }
/* level dimensions for a LOD and aspect (GR_ASPECT_8x1 0 .. 1x8 6: width x height) */
static void lod_dims(int lod, int aspect, int *w, int *h) {
    int s = lod_size(lod), r = aspect - 3;              /* < 0: wider, > 0: taller */
    *w = s; *h = s;
    if (r < 0) { *h = s >> -r; if (!*h) *h = 1; }
    if (r > 0) { *w = s >> r; if (!*w) *w = 1; }
}
static int texel_bytes(int fmt) { return fmt >= 8 ? 2 : 1; }
static uint32_t level_bytes(int lod, int aspect, int fmt) {
    int w, h;
    lod_dims(lod, aspect, &w, &h);
    uint32_t n = (uint32_t)(w * h * texel_bytes(fmt));
    return (n + 7) & ~7u;
}
static uint32_t mem_required(int small, int large, int aspect, int fmt) {
    uint32_t n = 0;
    for (int l = large; l <= small; l++) n += level_bytes(l, aspect, fmt);
    return n;
}

static uint32_t expand(uint32_t v, int bits) { return bits == 8 ? v : bits >= 4 ? (v << (8 - bits)) | (v >> (2 * bits - 8)) : v * 255 / ((1u << bits) - 1); }

static uint32_t decode_texel(const uint8_t *p, int fmt) {
    uint32_t v, r, g, b, a;
    switch (fmt) {
    case 0: v = p[0]; r = expand(v >> 5, 3); g = expand(v >> 2 & 7, 3); b = expand(v & 3, 2); a = 255; break;  /* RGB_332 */
    case 2: a = p[0]; r = g = b = 255; break;                                                  /* ALPHA_8 */
    case 3: r = g = b = p[0]; a = 255; break;                                                  /* INTENSITY_8 */
    case 4: v = p[0]; r = g = b = expand(v & 15, 4); a = expand(v >> 4, 4); break;             /* ALPHA_INTENSITY_44 */
    case 5: return palette[p[0]];                                                              /* P_8 */
    case 8: v = (uint32_t)(p[0] | p[1] << 8); a = v >> 8; r = expand(v >> 5 & 7, 3); g = expand(v >> 2 & 7, 3); b = expand(v & 3, 2); break;  /* ARGB_8332 */
    case 10: v = (uint32_t)(p[0] | p[1] << 8); r = expand(v >> 11, 5); g = expand(v >> 5 & 63, 6); b = expand(v & 31, 5); a = 255; break;
    case 11: v = (uint32_t)(p[0] | p[1] << 8); r = expand(v >> 10 & 31, 5); g = expand(v >> 5 & 31, 5); b = expand(v & 31, 5); a = v & 0x8000 ? 255 : 0; break;
    case 12: v = (uint32_t)(p[0] | p[1] << 8); a = expand(v >> 12, 4); r = expand(v >> 8 & 15, 4); g = expand(v >> 4 & 15, 4); b = expand(v & 15, 4); break;
    case 13: v = (uint32_t)(p[0] | p[1] << 8); r = g = b = v & 255; a = v >> 8; break;         /* ALPHA_INTENSITY_88 */
    case 14: v = (uint32_t)(p[0] | p[1] << 8); { uint32_t c = palette[v & 255]; return (c & 0xffffff) | (v >> 8) << 24; }  /* AP_88 */
    default: return 0xffff00ffu;
    }
    return r | g << 8 | b << 16 | a << 24;
}

static GTex *decode_texture(uint32_t start, int fmt, int small, int large, int aspect) {
    GTex *t = calloc(1, sizeof *t);
    t->start = start; t->fmt = (uint32_t)fmt; t->small = (uint32_t)small; t->large = (uint32_t)large; t->aspect = (uint32_t)aspect;
    t->pal_id = fmt == 5 || fmt == 14 ? pal_id : 0;
    uint32_t a = start;
    for (int l = large; l <= small && t->nlev < 9; l++) {
        int w, h, k = t->nlev++;
        lod_dims(l, aspect, &w, &h);
        t->w[k] = w; t->h[k] = h;
        t->lev[k] = malloc((size_t)w * h * 4);
        int tb = texel_bytes(fmt);
        for (int i = 0; i < w * h; i++) {
            uint32_t o = a + (uint32_t)(i * tb);
            t->lev[k][i] = o + (uint32_t)tb <= TMEM_SIZE ? decode_texel(tmem + o, fmt) : 0;
        }
        a += level_bytes(l, aspect, fmt);
    }
    t->end = a;
    t->scale = (float)(t->w[0] > t->h[0] ? t->w[0] : t->h[0]) / 256.0f;
    glide_stats.tex_decodes++;
    return t;
}

static void retire(GTex **p) { GTex *t = *p; *p = t->next; t->next = retired; retired = t; }

static void tex_invalidate(uint32_t lo, uint32_t hi) {
    for (unsigned b = 0; b < TEX_BUCKETS; b++)
        for (GTex **p = &tex_cache[b]; *p;) {
            if ((*p)->start < hi && lo < (*p)->end) retire(p);
            else p = &(*p)->next;
        }
}

static void free_tex(GTex *t) {
    if (t->gpu) glide_gpu_tex_free(t->gpu);
    for (int k = 0; k < t->nlev; k++) free(t->lev[k]);
    free(t);
}

static void select_texture(void) {
    if (!src_set) { cur.tex = NULL; return; }
    int pal = src_fmt == 5 || src_fmt == 14;
    GTex **head = &tex_cache[tex_bucket(src_start)];
    for (GTex **p = head; *p; p = &(*p)->next) {
        GTex *t = *p;
        if (t->start == src_start && t->fmt == src_fmt && t->small == src_small && t->large == src_large &&
            t->aspect == src_aspect) {
            if (pal && t->pal_id != pal_id) { retire(p); break; }      /* the same texels, an older palette */
            if (cur.tex != t) { cur.tex = t; dirty = 1; }
            return;
        }
    }
    GTex *t = decode_texture(src_start, (int)src_fmt, (int)src_small, (int)src_large, (int)src_aspect);
    t->next = *head;
    *head = t;
    cur.tex = t;
    dirty = 1;
}

/* ---- the frame */
static void frame_done(void) {
    list.nops = 0;
    list.nstates = 0;
    dirty = 1;
    nfog = 0;
    if (cur.fog_table) {               /* keep the current table as entry 0 of the next frame */
        memmove(fog_tables[0], cur.fog_table, sizeof fog_tables[0]);
        cur.fog_table = fog_tables[0];
        nfog = 1;
    }
}

static void free_textures(GTex *t) { while (t) { GTex *n = t->next; free_tex(t); t = n; } }

static void free_lfb_ops_of(GList *l) {
    for (unsigned k = 0; k < l->nops; k++) if (l->ops[k].kind == OP_LFB) { free(l->ops[k].lfb); l->ops[k].lfb = NULL; }
}
static void free_lfb_ops(void) { free_lfb_ops_of(&list); }

static uint64_t probe_frame_ns;         /* NFSPC_LATENCY_PROBE: the key time the frame being swapped answers */
static unsigned wdropped, wwaited;      /* frames dropped / waited for while the worker was busy (NFSPC_GLIDE_STATS) */
static void draw_list_of(const GList *l) {
    uint64_t t0 = host_ticks_ns();
    glide_raster(l, &tgt);
    glide_stats.raster_ms = (double)(host_ticks_ns() - t0) / 1e6;
    /* NFSPC_GLIDE_STATS=1: every 2 s the frames drawn and their mean drawing time */
    static int stats = -1;
    static uint64_t since;
    static unsigned frames;
    static double ms;
    if (stats < 0) stats = getenv("NFSPC_GLIDE_STATS") != NULL;
    if (!stats) return;
    frames++;
    ms += glide_stats.raster_ms;
    if (!since) since = t0;
    if (t0 - since >= 2000000000ull) {
        x86_log("[glide] %u frames in %.1f s, %.2f ms each to draw (%d x %d, %u triangles in the last), %u dropped, %u waited for\n",
                frames, (double)(t0 - since) / 1e9, ms / frames, tgt.w, tgt.h, glide_stats.tris, wdropped, wwaited);
        since = t0; frames = 0; ms = 0; wdropped = wwaited = 0;
    }
}
static void draw_list(void) { wait_idle(); draw_list_of(&list); }

/* NFSPC_GLIDE_STATS=1: every 2 s how long the game thread waited inside grBufferSwap and grLfbLock (it holds the guest
 * lock there: the game's other threads and timer callbacks wait too) */
enum { BLK_SWAP, BLK_LFB, BLK_N };
static void block_note(int kind, uint64_t t0) {
    static int stats = -1;
    static uint64_t since, total[BLK_N], most[BLK_N];
    static unsigned n[BLK_N];
    if (stats < 0) stats = getenv("NFSPC_GLIDE_STATS") != NULL;
    if (!stats) return;
    uint64_t now = host_ticks_ns(), d = now - t0;
    total[kind] += d; n[kind]++;
    if (d > most[kind]) most[kind] = d;
    if (!since) since = now;
    if (now - since >= 2000000000ull) {
        x86_log("[glide] in %.1f s: %u swaps waited %.1f ms (longest %.2f), %u LFB locks waited %.1f ms (longest %.2f)\n",
                (now - since) / 1e9, n[BLK_SWAP], total[BLK_SWAP] / 1e6, most[BLK_SWAP] / 1e6, n[BLK_LFB],
                total[BLK_LFB] / 1e6, most[BLK_LFB] / 1e6);
        since = now;
        memset(total, 0, sizeof total); memset(most, 0, sizeof most); memset(n, 0, sizeof n);
    }
}

static void present_target(void) {
    if (shown_w != tgt.w || shown_h != tgt.h) {
        free(shown);
        shown = malloc((size_t)tgt.w * tgt.h * 4);
        shown_w = tgt.w; shown_h = tgt.h;
    }
    static uint8_t lut[256];
    static float lut_gamma = -1;
    if (lut_gamma != gamma_value) {
        for (int k = 0; k < 256; k++) lut[k] = (uint8_t)lrintf(255.0f * powf(k / 255.0f, 1.0f / gamma_value));
        lut_gamma = gamma_value;
    }
    size_t n = (size_t)tgt.w * tgt.h;
    if (gamma_value == 1.0f) for (size_t k = 0; k < n; k++) shown[k] = tgt.color[k] | 0xff000000u;
    else for (size_t k = 0; k < n; k++) {
        uint32_t c = tgt.color[k];
        shown[k] = lut[c & 255] | (uint32_t)lut[c >> 8 & 255] << 8 | (uint32_t)lut[c >> 16 & 255] << 16 | 0xff000000u;
    }
    host_present_rgba(shown, tgt.w, tgt.h, tgt.w, (float)tgt.w / tgt.h);
}

/* ---- drawing on a worker thread: grBufferSwap hands the frame over and returns, so the game's loop does not wait
 * for the picture (NFS2's race loop drops simulation steps when its frames are slow). A frame that starts with a full
 * clear, handed over while the worker is still drawing, waits as the next frame and replaces one that waits already
 * (the newest is shown as soon as the worker is free; dropping it instead lost a third of the race's pictures to the
 * phase between the two). Any other frame (one that builds on the last picture) waits until both are drawn. Textures
 * replaced meanwhile are freed after the frames that may still use them. */
typedef GFrame Slot;
static Slot slots[2], *wcur, *wnext;    /* the frame being drawn and the one waiting (NULL: none) */
static int use_gpu;                     /* the host's GPU draws the frames (glide_vk.cpp), not the worker thread */
static pthread_mutex_t wm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wcv = PTHREAD_COND_INITIALIZER;
static int wstarted;

static void present_target(void);

static void *worker(void *arg) {
    (void)arg;
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    pthread_mutex_lock(&wm);
    for (;;) {
        while (!wnext) pthread_cond_wait(&wcv, &wm);
        wcur = wnext;
        wnext = NULL;
        pthread_mutex_unlock(&wm);
        draw_list_of(&wcur->l);
        present_target();
        free_lfb_ops_of(&wcur->l);
        wcur->l.nops = 0;
        wcur->l.nstates = 0;
        free_textures(wcur->retired);
        wcur->retired = NULL;
        pthread_mutex_lock(&wm);
        wcur = NULL;
        pthread_cond_broadcast(&wcv);
    }
    return NULL;
}

static void wait_idle(void) {
    if (!wstarted) return;
    pthread_mutex_lock(&wm);
    while (wcur || wnext) pthread_cond_wait(&wcv, &wm);
    pthread_mutex_unlock(&wm);
}

static int starts_with_full_clear(void) {
    for (unsigned k = 0; k < list.nops; k++) {
        const GOp *o = &list.ops[k];
        if (o->kind != OP_CLEAR) return 0;
        const GState *st = &list.states[o->state];
        if (st->rgb_mask && o->bb[0] <= 0 && o->bb[1] <= 0 && o->bb[2] >= tgt.w && o->bb[3] >= tgt.h) return 1;
    }
    return 0;
}

/* the frame to the worker (or the GPU); the list is empty afterwards. readback: the GPU copies the drawn framebuffer
 * into tgt.color (grLfbLock) */
/* who draws the frames: the host's GPU when it has one (NFSPC_GLIDE_CPU=1: the CPU), else the worker thread */
static void start_drawing(void) {
    if (wstarted) return;
    use_gpu = !getenv("NFSPC_GLIDE_CPU") && glide_gpu_start();
    x86_log("[glide] drawing on the %s\n", use_gpu ? "GPU" : "CPU");
    if (!use_gpu) {
        pthread_t th;
        pthread_create(&th, NULL, worker, NULL);
        pthread_detach(th);
    }
    wstarted = 1;
}

/* glide_pace: at most 60 swaps a second on a fixed schedule (a Voodoo's grBufferSwap waited for a 60 Hz monitor; a
 * game that animates per picture, such as NFS II SE's pause camera, then runs at its original speed on a 120 Hz
 * screen too). The game thread sleeps without the guest lock, so timers and sound go on. */
static void pace_60(void) {
    static uint64_t next;
    const uint64_t period = 1000000000ull / 60;
    uint64_t now = host_ticks_ns();
    if (next > now && next - now <= period) win32_unlocked_sleep_ns(next - now);
    now = host_ticks_ns();
    next = next + period > now && next + period - now <= period ? next + period : now + period;
}

/* waits of the game thread for the drawing side, without the guest lock (as a blocking driver call), so the game's
 * sound thread and timers go on: unless a game layer holds the other threads or an interrupt-time callback runs */
static int glide_release_begin(void) {
    int r = !x86_hold_threads && !x86_atomic_depth;
    if (r) x86_unlock();
    return r;
}
static void glide_release_end(int r) { if (r) x86_lock(); }

static void hand_over_rb(uint32_t *readback) {
    start_drawing();
    if (glide_pace && !readback) pace_60();
    if (use_gpu && glide_pace && !readback) {     /* the frame before still waits for the screen: wait for it */
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_nsec += 50000000;
        if (until.tv_nsec >= 1000000000) { until.tv_sec++; until.tv_nsec -= 1000000000; }
        int r = glide_release_begin();
        pthread_mutex_lock(&wm);
        while (wnext && pthread_cond_timedwait(&wcv, &wm, &until) == 0) {}
        pthread_mutex_unlock(&wm);
        glide_release_end(r);
    }
    if (!starts_with_full_clear()) {
        pthread_mutex_lock(&wm);
        wwaited += wcur || wnext;
        pthread_mutex_unlock(&wm);
        int r = glide_release_begin();
        wait_idle();
        glide_release_end(r);
    }
    pthread_mutex_lock(&wm);
    Slot *s = wnext ? wnext : &slots[wcur == &slots[0]];   /* the waiting frame's slot, else the one not being drawn */
    if (wnext) {                        /* replaced: its textures wait for the new frame */
        wdropped++;
        wnext = NULL;
        free_lfb_ops_of(&s->l);
    }
    pthread_mutex_unlock(&wm);
    GList t = s->l; s->l = list; list = t;
    list.nops = 0;
    list.nstates = 0;
    s->w = tgt.w; s->h = tgt.h; s->sx = tgt.sx; s->sy = tgt.sy; s->ox = tgt.ox;
    s->game_w = game_w; s->game_h = game_h; s->gamma = gamma_value;
    s->readback = readback;
    if (probe_frame_ns || !s->probe_ns) s->probe_ns = probe_frame_ns;   /* a replaced frame passes its probe on */
    {   /* NFSPC_STEP_ADDR=<hex>: the game's step counter goes with the picture (the host times new steps on screen) */
        static uint32_t step_addr; static int init;
        if (!init) { init = 1; const char *v = getenv("NFSPC_STEP_ADDR"); if (v) step_addr = (uint32_t)strtoul(v, NULL, 16); }
        s->step = step_addr ? rd32(step_addr) : 0;
    }
    memcpy(s->fog, fog_tables, sizeof s->fog[0] * nfog);
    for (unsigned k = 0; k < s->l.nstates; k++) {
        const float *f = s->l.states[k].fog_table;
        if (f >= fog_tables[0] && f < fog_tables[0] + 256 * 64) s->l.states[k].fog_table = s->fog[(f - fog_tables[0]) / 64];
    }
    if (retired) {                      /* appended to what a replaced frame left */
        GTex *e = retired;
        while (e->next) e = e->next;
        e->next = s->retired;
        s->retired = retired;
        retired = NULL;
    }
    pthread_mutex_lock(&wm);
    wnext = s;
    pthread_cond_signal(&wcv);
    pthread_mutex_unlock(&wm);
    frame_done();
}
static void hand_over(void) { hand_over_rb(NULL); }

/* ---- the GPU path: the host's main thread takes the frames (glide_vk.cpp) */
static GTex *gpu_reap;                  /* textures of drawn frames: freed once the GPU work after them finished */
static int readback_ready;

GFrame *glide_gpu_take(void) {
    /* called after the host waited for the last submitted GPU work: everything handed back before it is unused */
    free_textures(gpu_reap);
    gpu_reap = NULL;
    pthread_mutex_lock(&wm);
    if (wnext) { wcur = wnext; wnext = NULL; pthread_cond_broadcast(&wcv); }
    Slot *s = wcur;
    pthread_mutex_unlock(&wm);
    return s;
}

void glide_gpu_done(GFrame *s) {
    free_lfb_ops_of(&s->l);
    s->l.nops = 0;
    s->l.nstates = 0;
    if (s->retired) {
        GTex *e = s->retired;
        while (e->next) e = e->next;
        e->next = gpu_reap;
        gpu_reap = s->retired;
        s->retired = NULL;
    }
    pthread_mutex_lock(&wm);
    wcur = NULL;
    pthread_cond_broadcast(&wcv);
    pthread_mutex_unlock(&wm);
}

void glide_gpu_readback_done(void) {
    pthread_mutex_lock(&wm);
    readback_ready = 1;
    pthread_cond_broadcast(&wcv);
    pthread_mutex_unlock(&wm);
}

/* the frame so far drawn by the GPU and copied into tgt.color */
static void gpu_readback(void) {
    pthread_mutex_lock(&wm);
    readback_ready = 0;
    pthread_mutex_unlock(&wm);
    hand_over_rb(tgt.color);
    /* a frame or more: held there, the guest lock starved NFS5's sound thread during its movies (crackle) */
    int r = glide_release_begin();
    pthread_mutex_lock(&wm);
    while (!readback_ready) pthread_cond_wait(&wcv, &wm);
    pthread_mutex_unlock(&wm);
    glide_release_end(r);
}

void glide_render_pending(int present) {
    draw_list();
    if (present) present_target();
}
void glide_discard_pending(void) { free_lfb_ops(); frame_done(); }
static void free_retired(void) { wait_idle(); free_textures(retired); retired = NULL; }

/* ---- API */
#define F(n) static void n(X86 *c)
static float argf(X86 *c, int n) { uint32_t v = ARG(n); float f; memcpy(&f, &v, 4); return f; }

F(grGlideInit) {
    gtrace = getenv("NFSPC_GLIDE_TRACE") ? atoi(getenv("NFSPC_GLIDE_TRACE")) : 0;
    if (getenv("NFSPC_GLIDE_CALLERS")) callers_frame = atoi(getenv("NFSPC_GLIDE_CALLERS"));
    if (getenv("NFSPC_GLIDE_CODE")) sscanf(getenv("NFSPC_GLIDE_CODE"), "%x-%x", &code_lo, &code_hi);
    GTRACE("grGlideInit\n");
    RET(c, 0, 0);
}
F(grGlideShutdown) { RET(c, 0, 0); }
F(grGlideGetVersion) { if (ARG(0)) snprintf(gstr(ARG(0)), 80, "2.43"); RET(c, 1, 0); }
/* GrHwConfiguration: num_sst, then GrSstConfig_t: type (0 Voodoo) and GrVoodooConfig_t: fbRam, fbiRev, nTexelfx,
 * sliDetect, tmuConfig[3] {tmuRev, tmuRam} */
F(grSstQueryHardware) {
    uint32_t p = ARG(0);
    memset(M + p, 0, 4 + 4 * 44);
    wr32(p, 1);
    wr32(p + 4, 0);
    wr32(p + 8, 4);                 /* 4 MB frame buffer */
    wr32(p + 12, 2);
    wr32(p + 16, 1);                /* one TMU */
    wr32(p + 20, 0);
    wr32(p + 24, 1);
    wr32(p + 28, 4);                /* 4 MB texture memory */
    GTRACE("grSstQueryHardware\n");
    RET(c, 1, 1);
}
F(grSstSelect) { RET(c, 1, 0); }
/* Glide 2.4x additions (first used by NFS III's Voodoo 2 driver) */
F(grSstQueryBoards) { if (ARG(0)) wr32(ARG(0), 1); RET(c, 1, 1); }
F(grSstVRetraceOn) { RET(c, 0, 1); }
F(grSstControl) { RET(c, 1, 1); }
F(grSstScreenWidth) { RET(c, 0, (uint32_t)game_w); }
F(grSstScreenHeight) { RET(c, 0, (uint32_t)game_h); }
F(grBufferNumPending) { RET(c, 0, 0); }
F(grHints) { RET(c, 2, 0); }
F(grTexLodBiasValue) { RET(c, 2, 0); }
F(grSstWinOpen) {
    static const short res[][2] = {{320, 200}, {320, 240}, {400, 256}, {512, 384}, {640, 200}, {640, 350}, {640, 400},
        {640, 480}, {800, 600}, {960, 720}, {856, 480}, {512, 256}, {1024, 768}, {1280, 1024}, {1600, 1200}, {400, 300}};
    uint32_t r = ARG(1);
    if (r < 16) { game_w = res[r][0]; game_h = res[r][1]; }
    color_fmt = (int)ARG(3);
    origin_lower = ARG(4) == 1;
    x86_log("[glide] grSstWinOpen %d x %d, colour format %d, origin %s\n", game_w, game_h, color_fmt, origin_lower ? "lower" : "upper");
    host_set_mode(game_w, game_h, 16);
    setup_target();
    memset(&cur, 0, sizeof cur);
    cur.cc_fn = 1; cur.ac_fn = 1;               /* iterated colour and alpha */
    cur.tc_fn = 1; cur.tc_afn = 1;
    cur.bl_s = 4; cur.bl_d = 0; cur.bl_as = 4; cur.bl_ad = 0;
    cur.at_fn = 7;
    cur.depth_fn = 1; cur.depth_mask = 1;
    cur.rgb_mask = 1; cur.a_mask = 1;
    set_clip_full();
    dirty = 1;
    RET(c, 7, 1);
}
F(grSstWinClose) { RET(c, 0, 0); }
F(grSstIdle) { RET(c, 0, 0); }
F(grSstIsBusy) { RET(c, 0, 0); }
F(grSstStatus) { RET(c, 0, 0x0fffffc0u); }

F(grBufferClear) {
    GOp *o = new_op(OP_CLEAR);
    o->state = state_index();
    o->color = (to_rgba(ARG(0)) & 0xffffff) | (ARG(1) & 255) << 24;
    uint32_t d = ARG(2) & 0xffff;
    o->depth = cur.depth_mode == 2 || cur.depth_mode == 4 ? (d == 0xffff ? 1e30f : (float)d) : (float)d;
    memcpy(o->bb, cur.clip, sizeof o->bb);
    if (gtrace >= 2) GTRACE("grBufferClear %08x %02x %04x\n", ARG(0), ARG(1), ARG(2));
    RET(c, 3, 0);
}

F(grBufferSwap) {
    uint64_t blk_t0 = host_ticks_ns();
    lfb_mirror = 0;
    print_callers();
    frame_no++;
    if (gtrace >= 2) GTRACE("grBufferSwap %u (%u ops)\n", ARG(0), list.nops);
    glide_stats.tris = 0; glide_stats.clears = 0; glide_stats.lfb = 0;
    for (unsigned k = 0; k < list.nops; k++) {
        if (list.ops[k].kind == OP_TRI) glide_stats.tris++;
        else if (list.ops[k].kind == OP_CLEAR) glide_stats.clears++;
        else glide_stats.lfb++;
    }
    /* NFSPC_LATENCY_PROBE=<hex address>: the first picture after a key down drawn after the 32-bit word there changed
     * (Porsche Unleashed's camera mode 0x627f3c, the C key) answers it */
    static uint32_t probe_addr, probe_last;
    static int probe_init;
    if (!probe_init) {
        probe_init = 1;
        const char *v = getenv("NFSPC_LATENCY_PROBE");
        if (v) probe_addr = (uint32_t)strtoul(v, NULL, 16);
        if (probe_addr) probe_last = rd32(probe_addr);
    }
    probe_frame_ns = 0;
    if (probe_addr) {
        uint32_t now_v = rd32(probe_addr);
        if (now_v != probe_last && host_probe_key_ns) {
            probe_frame_ns = host_probe_key_ns;
            host_probe_key_ns = 0;
            x86_log("[probe] the game's answering picture %.1f ms after the key (word %x -> %x)\n",
                    (host_ticks_ns() - probe_frame_ns) / 1e6, probe_last, now_v);
        }
        probe_last = now_v;
    }
    if (glide_hide || (glide_frame_check && !glide_frame_check())) {   /* drawn but not shown */
        free_lfb_ops();
        frame_done();
    } else if (!glide_swap_hook || use_gpu) hand_over();
    else {
        if (!glide_swap_hook()) {
            draw_list();
            present_target();
        }
        free_lfb_ops();
        frame_done();
        free_retired();
    }
    setup_target();
    block_note(BLK_SWAP, blk_t0);
    RET(c, 1, 0);
}
F(grRenderBuffer) { RET(c, 1, 0); }
static void clip_to_target(void) {
    float x0 = (float)game_clip[0], y0 = (float)game_clip[1], x1 = (float)game_clip[2], y1 = (float)game_clip[3];
    cur.clip[0] = (int)lrintf(x0 * tgt.sx + tgt.ox);
    cur.clip[2] = (int)lrintf(x1 * tgt.sx + tgt.ox);
    /* the full game width means the full framebuffer (16:9: the sides too) */
    if (game_clip[0] == 0) cur.clip[0] = 0;
    if (game_clip[2] >= (uint32_t)game_w) cur.clip[2] = tgt.w;
    cur.clip[1] = (int)lrintf(y0 * tgt.sy);
    cur.clip[3] = game_clip[3] >= (uint32_t)game_h ? tgt.h : (int)lrintf(y1 * tgt.sy);
    if (cur.clip[0] < 0) cur.clip[0] = 0;
    if (cur.clip[1] < 0) cur.clip[1] = 0;
    if (cur.clip[2] > tgt.w) cur.clip[2] = tgt.w;
    if (cur.clip[3] > tgt.h) cur.clip[3] = tgt.h;
    dirty = 1;
}
F(grClipWindow) {
    for (int i = 0; i < 4; i++) game_clip[i] = ARG(i);
    clip_to_target();
    GTRACE("grClipWindow %u %u %u %u\n", ARG(0), ARG(1), ARG(2), ARG(3));
    RET(c, 4, 0);
}

F(grColorCombine) {
    cur.cc_fn = (uint8_t)ARG(0); cur.cc_fac = (uint8_t)ARG(1); cur.cc_loc = (uint8_t)ARG(2); cur.cc_oth = (uint8_t)ARG(3); cur.cc_inv = ARG(4) != 0;
    dirty = 1;
    GTRACE("grColorCombine %u %u %u %u %u\n", ARG(0), ARG(1), ARG(2), ARG(3), ARG(4));
    RET(c, 5, 0);
}
F(grAlphaCombine) {
    cur.ac_fn = (uint8_t)ARG(0); cur.ac_fac = (uint8_t)ARG(1); cur.ac_loc = (uint8_t)ARG(2); cur.ac_oth = (uint8_t)ARG(3); cur.ac_inv = ARG(4) != 0;
    dirty = 1;
    GTRACE("grAlphaCombine %u %u %u %u %u\n", ARG(0), ARG(1), ARG(2), ARG(3), ARG(4));
    RET(c, 5, 0);
}
F(grTexCombine) {
    if (ARG(0) == 0) {
        cur.tc_fn = (uint8_t)ARG(1); cur.tc_fac = (uint8_t)ARG(2); cur.tc_afn = (uint8_t)ARG(3); cur.tc_afac = (uint8_t)ARG(4);
        cur.tc_inv = ARG(5) != 0; cur.tc_ainv = ARG(6) != 0;
        dirty = 1;
    }
    GTRACE("grTexCombine %u: %u %u %u %u %u %u\n", ARG(0), ARG(1), ARG(2), ARG(3), ARG(4), ARG(5), ARG(6));
    RET(c, 7, 0);
}
/* grTexCombineFunction (Glide 2 shorthand) for one TMU: decal and the modes that need a second TMU show the texel;
 * zero/one/other as named (other: nothing upstream) */
F(grTexCombineFunction) {
    if (ARG(0) == 0) {
        uint32_t f = ARG(1);
        cur.tc_fac = 0; cur.tc_afac = 0; cur.tc_inv = 0; cur.tc_ainv = 0;
        if (f == 0 || f == 2) { cur.tc_fn = 0; cur.tc_afn = 0; }
        else if (f == 10) { cur.tc_fn = 0; cur.tc_afn = 0; cur.tc_inv = 1; cur.tc_ainv = 1; }
        else { cur.tc_fn = 1; cur.tc_afn = 1; }
        dirty = 1;
    }
    GTRACE("grTexCombineFunction %u %u\n", ARG(0), ARG(1));
    RET(c, 2, 0);
}
F(grAlphaBlendFunction) {
    cur.bl_s = (uint8_t)ARG(0); cur.bl_d = (uint8_t)ARG(1); cur.bl_as = (uint8_t)ARG(2); cur.bl_ad = (uint8_t)ARG(3);
    dirty = 1;
    GTRACE("grAlphaBlendFunction %u %u %u %u\n", ARG(0), ARG(1), ARG(2), ARG(3));
    RET(c, 4, 0);
}
F(grAlphaTestFunction) { cur.at_fn = (uint8_t)ARG(0); dirty = 1; GTRACE("grAlphaTestFunction %u\n", ARG(0)); RET(c, 1, 0); }
F(grAlphaTestReferenceValue) { cur.at_ref = (uint8_t)ARG(0); dirty = 1; RET(c, 1, 0); }
F(grChromakeyMode) { cur.chroma = ARG(0) != 0; dirty = 1; GTRACE("grChromakeyMode %u\n", ARG(0)); RET(c, 1, 0); }
F(grChromakeyValue) { cur.chroma_rgb = to_rgba(ARG(0)) & 0xffffff; dirty = 1; GTRACE("grChromakeyValue %08x\n", ARG(0)); RET(c, 1, 0); }
F(grConstantColorValue) {
    uint32_t v = to_rgba(ARG(0));
    for (int k = 0; k < 4; k++) cur.konst[k] = (float)(v >> (8 * k) & 255) / 255.0f;
    dirty = 1;
    RET(c, 1, 0);
}
F(grCullMode) { cur.cull = (uint8_t)ARG(0); dirty = 1; GTRACE("grCullMode %u\n", ARG(0)); RET(c, 1, 0); }
F(grDepthBufferMode) { cur.depth_mode = (uint8_t)ARG(0); dirty = 1; GTRACE("grDepthBufferMode %u\n", ARG(0)); RET(c, 1, 0); }
F(grDepthBufferFunction) { cur.depth_fn = (uint8_t)ARG(0); dirty = 1; GTRACE("grDepthBufferFunction %u\n", ARG(0)); RET(c, 1, 0); }
F(grDepthMask) { cur.depth_mask = ARG(0) != 0; dirty = 1; RET(c, 1, 0); }
F(grDepthBiasLevel) { cur.depth_bias = (int16_t)ARG(0); dirty = 1; RET(c, 1, 0); }
F(grColorMask) { cur.rgb_mask = ARG(0) != 0; cur.a_mask = ARG(1) != 0; dirty = 1; RET(c, 2, 0); }
F(grDitherMode) { RET(c, 1, 0); }
F(grFogMode) { cur.fog_mode = (uint8_t)(ARG(0) & 0xff); dirty = 1; GTRACE("grFogMode %x\n", ARG(0)); RET(c, 1, 0); }
F(grFogColorValue) {
    uint32_t v = to_rgba(ARG(0));
    for (int k = 0; k < 3; k++) cur.fog_rgb[k] = (float)(v >> (8 * k) & 255) / 255.0f;
    dirty = 1;
    GTRACE("grFogColorValue %08x\n", ARG(0));
    RET(c, 1, 0);
}
F(grFogTable) {
    if (nfog == 256) nfog = 1;
    float *t = fog_tables[nfog++];
    for (int k = 0; k < 64; k++) t[k] = rd8(ARG(0) + k) / 255.0f;
    cur.fog_table = t;
    dirty = 1;
    GTRACE("grFogTable %u %u .. %u\n", rd8(ARG(0)), rd8(ARG(0) + 32), rd8(ARG(0) + 63));
    RET(c, 1, 0);
}
/* guFogGenerateExp: table[i] = (1 - e^(-density * w_i)) * 255, w_i as the hardware indexes the table */
static float fog_w(int i) { return powf(2.0f, 3.0f + (float)(i >> 2)) / (float)(8 - (i & 3)); }
F(guFogGenerateExp) {
    float d = argf(c, 1);
    for (int i = 0; i < 64; i++) {
        float f = 1.0f - expf(-d * fog_w(i));
        wr8(ARG(0) + i, (uint8_t)lrintf((f < 0 ? 0 : f > 1 ? 1 : f) * 255.0f));
    }
    GTRACE("guFogGenerateExp %g\n", d);
    RET(c, 2, 0);
}
F(grGammaCorrectionValue) { gamma_value = argf(c, 0); if (gamma_value < 0.3f) gamma_value = 1.0f; GTRACE("grGammaCorrectionValue %g\n", gamma_value); RET(c, 1, 0); }

/* textures */
F(grTexMinAddress) { RET(c, 1, 0); }
F(grTexMaxAddress) { RET(c, 1, TMEM_SIZE); }
F(grTexCalcMemRequired) { RET(c, 4, mem_required((int)ARG(0), (int)ARG(1), (int)ARG(2), (int)ARG(3))); }
/* a mipmap from guest memory into texture memory (Glide 2 LOD and aspect encodings) */
static void tex_download(uint32_t start, int small, int large, int aspect, int fmt, uint32_t data) {
    uint32_t n = mem_required(small, large, aspect, fmt);
    if (start + n > TMEM_SIZE) n = start < TMEM_SIZE ? TMEM_SIZE - start : 0;
    /* the source holds the levels packed without the 8-byte alignment of texture memory */
    uint32_t a = start, s = data;
    for (int l = large; l <= small; l++) {
        int w, h;
        lod_dims(l, aspect, &w, &h);
        uint32_t len = (uint32_t)(w * h * texel_bytes(fmt));
        if (a + len <= TMEM_SIZE) memcpy(tmem + a, M + s, len);
        s += len;
        a += level_bytes(l, aspect, fmt);
    }
    tex_invalidate(start, start + n);
    if (src_set && src_start < start + n && start < src_start + 1) { cur.tex = NULL; dirty = 1; }
    if (gtrace >= 2) {
        unsigned nz = 0, hi = 0;
        for (uint32_t k = 0; k + 1 < n && start + k + 1 < TMEM_SIZE; k += 2) { nz += tmem[start + k] || tmem[start + k + 1]; hi += tmem[start + k + 1] >> 7; }
        GTRACE("grTexDownloadMipMap at %x: lod %d..%d aspect %d fmt %d (%u bytes, %u non-zero texels, %u with the top bit)\n",
               start, large, small, aspect, fmt, n, nz, hi);
    }
}
static void tex_source(uint32_t start, uint32_t small, uint32_t large, uint32_t aspect, uint32_t fmt) {
    src_start = start; src_small = small; src_large = large; src_aspect = aspect; src_fmt = fmt;
    src_set = 1;
    select_texture();
}
/* GrTexInfo: smallLod, largeLod, aspectRatio, format, data */
F(grTexDownloadMipMap) {
    uint32_t info = ARG(3);
    tex_download(ARG(1), (int)rd32(info), (int)rd32(info + 4), (int)rd32(info + 8), (int)rd32(info + 12), rd32(info + 16));
    RET(c, 4, 0);
}
F(grTexSource) {
    uint32_t info = ARG(3);
    tex_source(ARG(1), rd32(info), rd32(info + 4), rd32(info + 8), rd32(info + 12));
    RET(c, 4, 0);
}
static void tex_table(uint32_t type, uint32_t p) {
    if (type == 2) {                           /* GR_TEXTABLE_PALETTE: 256 x 0xAARRGGBB */
        for (int k = 0; k < 256; k++) {
            uint32_t v = rd32(p + 4 * (uint32_t)k);
            palette[k] = (v >> 16 & 255) | (v & 0xff00) | (v & 255) << 16 | 0xff000000u;
        }
        pal_id++;
        if (src_set && (src_fmt == 5 || src_fmt == 14)) select_texture();
    }
    GTRACE("grTexDownloadTable type %u\n", type);
}
F(grTexDownloadTable) { tex_table(ARG(1), ARG(2)); RET(c, 3, 0); }
F(grTexFilterMode) { cur.filt_min = (uint8_t)ARG(1); cur.filt_mag = (uint8_t)ARG(2); dirty = 1; GTRACE("grTexFilterMode %u %u\n", ARG(1), ARG(2)); RET(c, 3, 0); }
F(grTexClampMode) { cur.clamp_s = (uint8_t)ARG(1); cur.clamp_t = (uint8_t)ARG(2); dirty = 1; RET(c, 3, 0); }
F(grTexMipMapMode) { cur.mip_mode = (uint8_t)ARG(1); dirty = 1; GTRACE("grTexMipMapMode %u %u\n", ARG(1), ARG(2)); RET(c, 3, 0); }

/* a vertex's position in framebuffer pixels (oow set first) */
static void place(GVtx *v, float x, float y) {
    /* the Voodoo takes x and y as signed 12.4 fixed point (the low 16 bits): games add a snap bias (3 << 18, so that
     * the float's mantissa holds those bits) and leave it in */
    float gx = (float)(int16_t)(int32_t)lrint((double)x * 16.0) / 16.0f;
    float gy = (float)(int16_t)(int32_t)lrint((double)y * 16.0) / 16.0f;
    if (v->oow != 1.0f) {
        if (x_scale != 1.0f) gx = (gx - (float)game_w * 0.5f) * x_scale + (float)game_w * 0.5f;
        gx += x_bias;
    }
    v->x = gx * tgt.sx + tgt.ox;
    v->y = (origin_lower ? game_h - gy : gy) * tgt.sy;
}
/* Glide 3: where grVertexLayout put each parameter in a vertex (byte offset, -1: not there) */
static int glide3;
static struct { int xy, z, q, a, rgb, pargb, st0, q0; } lay = {0, -1, -1, -1, -1, -1, -1, -1};
static float rdf(uint32_t p) { float f; memcpy(&f, M + p, 4); return f; }
static void read_vtx3(uint32_t p, GVtx *v) {
    v->oow = lay.q >= 0 ? rdf(p + (uint32_t)lay.q) : lay.q0 >= 0 ? rdf(p + (uint32_t)lay.q0) : 1.0f;
    place(v, rdf(p + (uint32_t)lay.xy), rdf(p + (uint32_t)lay.xy + 4));
    v->ooz = lay.z >= 0 ? rdf(p + (uint32_t)lay.z) : 0;
    if (lay.pargb >= 0) {
        uint32_t c = rd32(p + (uint32_t)lay.pargb);
        v->a = (float)(c >> 24); v->r = (float)(c >> 16 & 255); v->g = (float)(c >> 8 & 255); v->b = (float)(c & 255);
    } else {
        v->r = lay.rgb >= 0 ? rdf(p + (uint32_t)lay.rgb) : 0;
        v->g = lay.rgb >= 0 ? rdf(p + (uint32_t)lay.rgb + 4) : 0;
        v->b = lay.rgb >= 0 ? rdf(p + (uint32_t)lay.rgb + 8) : 0;
        v->a = 255;
    }
    if (lay.a >= 0) v->a = rdf(p + (uint32_t)lay.a);
    v->sow = lay.st0 >= 0 ? rdf(p + (uint32_t)lay.st0) : 0;
    v->tow = lay.st0 >= 0 ? rdf(p + (uint32_t)lay.st0 + 4) : 0;
}
/* drawing: GrVertex x y z r g b ooz a oow, tmuvtx[0] sow tow oow (Glide 2), or the layout's (Glide 3) */
static void read_vtx(uint32_t p, GVtx *v) {
    if (glide3) { read_vtx3(p, v); return; }
    float f[12];
    memcpy(f, M + p, sizeof f);
    v->oow = f[8];
    place(v, f[0], f[1]);
    v->r = f[3]; v->g = f[4]; v->b = f[5]; v->ooz = f[6]; v->a = f[7];
    v->sow = f[9]; v->tow = f[10];
}
static void add_tri(const GVtx *a, const GVtx *b, const GVtx *d) {
    GOp *o = new_op(OP_TRI);
    o->v[0] = *a; o->v[1] = *b; o->v[2] = *d;
    o->state = state_index();
    float x0 = fminf(a->x, fminf(b->x, d->x)), x1 = fmaxf(a->x, fmaxf(b->x, d->x));
    float y0 = fminf(a->y, fminf(b->y, d->y)), y1 = fmaxf(a->y, fmaxf(b->y, d->y));
    const int *cl = list.states[o->state].clip;
    o->bb[0] = (int)floorf(x0); o->bb[1] = (int)floorf(y0); o->bb[2] = (int)ceilf(x1) + 1; o->bb[3] = (int)ceilf(y1) + 1;
    if (o->bb[0] < cl[0]) o->bb[0] = cl[0];
    if (o->bb[1] < cl[1]) o->bb[1] = cl[1];
    if (o->bb[2] > cl[2]) o->bb[2] = cl[2];
    if (o->bb[3] > cl[3]) o->bb[3] = cl[3];
    if (o->bb[0] >= o->bb[2] || o->bb[1] >= o->bb[3]) list.nops--;
}
/* NFSPC_GLIDE_CALLERS=<frame>: in that frame (counted by grBufferSwap), the triangles grouped by the first four
 * return addresses into the game's code (NFSPC_GLIDE_CODE=lo-hi, hex; default 401000-534000) found on the guest stack,
 * with their count, x range (game coordinates, before any bias) and whether 1/w was 1 (screen-space) or not: finds
 * which game function draws what (a test aid) */
typedef struct { uint32_t ra[4]; unsigned n, persp; float x0, x1; } Caller;
static Caller callers[256];
static unsigned ncallers;
static void note_caller(X86 *c, uint32_t vp, int nv) {
    if (frame_no != callers_frame) return;
    Caller k = { .x0 = 1e9f, .x1 = -1e9f };
    int n = 0;
    for (uint32_t a = c->r[ESP]; a < c->r[ESP] + 4 * 160 && n < 4; a += 4) {
        uint32_t v = rd32(a);
        if (v >= code_lo && v < code_hi) k.ra[n++] = v;
    }
    unsigned i;
    for (i = 0; i < ncallers && memcmp(callers[i].ra, k.ra, sizeof k.ra); i++) {}
    if (i == ncallers) { if (ncallers == 256) return; callers[ncallers++] = k; }
    for (int j = 0; j < nv; j++) {
        uint32_t p = rd32(vp + 4u * (uint32_t)j);
        float x = rdf(p + (uint32_t)(glide3 ? lay.xy : 0));   /* Glide 3: where grVertexLayout put x and q */
        float oow = !glide3 ? rdf(p + 32) : lay.q >= 0 ? rdf(p + (uint32_t)lay.q) : 1.0f;
        if (x < callers[i].x0) callers[i].x0 = x;
        if (x > callers[i].x1) callers[i].x1 = x;
        if (oow != 1.0f) callers[i].persp = 1;
    }
    callers[i].n++;
}
static void print_callers(void) {
    if (frame_no != callers_frame) return;
    for (unsigned i = 0; i < ncallers; i++)
        x86_log("[glide] callers %08x %08x %08x %08x: %u triangles or lines, x %.1f..%.1f%s\n", callers[i].ra[0], callers[i].ra[1],
                callers[i].ra[2], callers[i].ra[3], callers[i].n, callers[i].x0, callers[i].x1, callers[i].persp ? ", perspective" : "");
}

F(grDrawTriangle) {
    GVtx v[3];
    note_caller(c, c->r[ESP] + 4, 3);
    for (int k = 0; k < 3; k++) read_vtx(ARG(k), &v[k]);
    if (gtrace >= 3) {
        for (int k = 0; k < 3; k++) {
            float f[12]; memcpy(f, M + ARG(k), sizeof f);
            if (!k) GTRACE("  from %08x\n", rd32(c->r[ESP]));
            GTRACE("  v%d: %g %g z %g rgb %g %g %g ooz %g a %g oow %g | %g %g %g\n", k, f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8], f[9], f[10], f[11]);
        }
    }
    add_tri(&v[0], &v[1], &v[2]);
    RET(c, 3, 0);
}
/* antialiased triangles and lines: drawn as plain ones (edge flags ignored) */
F(grAADrawTriangle) {
    GVtx v[3];
    note_caller(c, c->r[ESP] + 4, 3);
    for (int k = 0; k < 3; k++) read_vtx(ARG(k), &v[k]);
    add_tri(&v[0], &v[1], &v[2]);
    RET(c, 6, 0);
}
/* a line: a quad one game pixel wide; a point: one game pixel */
F(grDrawLine) {
    GVtx a, b;
    note_caller(c, c->r[ESP] + 4, 2);
    read_vtx(ARG(0), &a);
    read_vtx(ARG(1), &b);
    float dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
    if (len > 0) {
        float nx = -dy / len * 0.5f * tgt.sx, ny = dx / len * 0.5f * tgt.sy;
        GVtx q[4] = {a, a, b, b};
        q[0].x += nx; q[0].y += ny; q[1].x -= nx; q[1].y -= ny; q[2].x -= nx; q[2].y -= ny; q[3].x += nx; q[3].y += ny;
        uint8_t cull = cur.cull;
        if (cull) { cur.cull = 0; dirty = 1; }
        add_tri(&q[0], &q[1], &q[2]);
        add_tri(&q[0], &q[2], &q[3]);
        if (cull) { cur.cull = cull; dirty = 1; }
    }
    RET(c, 2, 0);
}
F(grDrawPoint) {
    GVtx a;
    read_vtx(ARG(0), &a);
    GVtx q[4] = {a, a, a, a};
    q[1].x += tgt.sx; q[2].x += tgt.sx; q[2].y += tgt.sy; q[3].y += tgt.sy;
    uint8_t cull = cur.cull;
    if (cull) { cur.cull = 0; dirty = 1; }
    add_tri(&q[0], &q[1], &q[2]);
    add_tri(&q[0], &q[2], &q[3]);
    if (cull) { cur.cull = cull; dirty = 1; }
    RET(c, 1, 0);
}

/* ---- the linear frame buffer. A write lock hands the game a 16-bit buffer filled with the frame drawn so far at game
 * size; at unlock the pixels the game changed become an LFB operation. The stride is 2048 bytes as on a Voodoo 2 (up
 * to 1024 pixels wide); wider modes (Porsche Unleashed offers 1280 x 1024 and 1600 x 1200) get 4096, and the buffer
 * has the mode's rows: a fixed 2048 x 1024 buffer was overrun at 1600 x 1200 (a crash at the race start). The game
 * reads the stride from GrLfbInfo_t. */
static uint32_t lfb_buf, lfb_stride, lfb_rows;  /* guest buffer */
static uint16_t *lfb_before;
static int lfb_locked_write, lfb_fmt;

static uint32_t glide_lfb_stride(int w) { return w * 2 <= 2048 ? 2048u : 4096u; }
static void lfb_fit(void) {
    uint32_t stride = glide_lfb_stride(game_w), rows = game_h > 1024 ? (uint32_t)game_h : 1024u;
    if (lfb_buf && stride == lfb_stride && rows <= lfb_rows) return;
    if (lfb_buf) x86_free(lfb_buf);
    lfb_buf = x86_alloc(stride * rows, 4096);
    lfb_mirror = 0;
    lfb_stride = stride; lfb_rows = rows;
}

static uint16_t to565(uint32_t c) { return (uint16_t)(((c & 255) >> 3) << 11 | ((c >> 8 & 255) >> 2) << 5 | (c >> 16 & 255) >> 3); }

/* the frame so far, sampled at game pixel centres, as 565 */
static void read_back(uint32_t dst, uint32_t stride, int x0, int y0, int w, int h) {
    start_drawing();
    if (use_gpu) gpu_readback();
    else {
        draw_list();
        /* the list is drawn: keep the picture as the new base (a clear-less continuation) */
        free_lfb_ops();
        list.nops = 0;
    }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int fx = (int)((x0 + x + 0.5f) * tgt.sx + tgt.ox), fy = (int)((y0 + y + 0.5f) * tgt.sy);
            if (fx < 0) fx = 0;
            if (fx >= tgt.w) fx = tgt.w - 1;
            if (fy >= tgt.h) fy = tgt.h - 1;
            wr16(dst + (uint32_t)y * stride + 2u * (uint32_t)x, to565(tgt.color[(size_t)fy * tgt.w + fx]));
        }
}

static uint32_t from_src(const uint8_t *p, int fmt, int *ok) {
    uint32_t v, r, g, b, a = 255;
    *ok = 1;
    switch (fmt) {
    case 0: v = (uint32_t)(p[0] | p[1] << 8); r = expand(v >> 11, 5); g = expand(v >> 5 & 63, 6); b = expand(v & 31, 5); break;
    case 1: v = (uint32_t)(p[0] | p[1] << 8); r = expand(v >> 10 & 31, 5); g = expand(v >> 5 & 31, 5); b = expand(v & 31, 5); break;
    case 2: v = (uint32_t)(p[0] | p[1] << 8); r = expand(v >> 10 & 31, 5); g = expand(v >> 5 & 31, 5); b = expand(v & 31, 5); a = v >> 15 ? 255 : 0; break;
    case 4: case 5: v = (uint32_t)(p[0] | p[1] << 8 | p[2] << 16 | p[3] << 24); r = v >> 16 & 255; g = v >> 8 & 255; b = v & 255; if (fmt == 5) a = v >> 24; break;
    default: *ok = 0; return 0;
    }
    return r | g << 8 | b << 16 | a << 24;
}

static void add_lfb(int x, int y, int w, int h, uint32_t *px) {
    GOp *o = new_op(OP_LFB);
    o->state = state_index();
    o->lx = x; o->ly = y; o->lw = w; o->lh = h;
    o->lfb = px;
    o->bb[0] = (int)floorf(x * tgt.sx + tgt.ox); o->bb[1] = (int)floorf(y * tgt.sy);
    o->bb[2] = (int)ceilf((x + w) * tgt.sx + tgt.ox); o->bb[3] = (int)ceilf((y + h) * tgt.sy);
    if (o->bb[0] < 0) o->bb[0] = 0;
    if (o->bb[2] > tgt.w) o->bb[2] = tgt.w;
    if (o->bb[3] > tgt.h) o->bb[3] = tgt.h;
}

/* GrLfbInfo_t: size, lfbPtr, strideInBytes, writeMode, origin */
F(grLfbLock) {
    uint32_t type = ARG(0) & 1, info = ARG(5);
    lfb_fit();
    uint64_t blk_t0 = host_ticks_ns();
    int fmt = ARG(2) == 0xff ? 0 : (int)ARG(2);
    if (!(lfb_mirror && (int)ARG(1) == mirror_buffer && game_w == mirror_w && game_h == mirror_h && fmt == 0))
        read_back(lfb_buf, lfb_stride, 0, 0, game_w, game_h);
    lfb_mirror = 1; mirror_buffer = (int)ARG(1); mirror_w = game_w; mirror_h = game_h;
    if (type == 1 && fmt != 0) lfb_mirror = 0;     /* the copy then holds another format than a readback gives */
    block_note(BLK_LFB, blk_t0);
    if (type == 1) {
        free(lfb_before);
        lfb_before = malloc((size_t)lfb_stride * game_h);
        memcpy(lfb_before, M + lfb_buf, (size_t)lfb_stride * game_h);
        lfb_locked_write = 1;
        lfb_fmt = ARG(2) == 0xff ? 0 : (int)ARG(2);
    }
    wr32(info + 4, lfb_buf);
    wr32(info + 8, lfb_stride);
    wr32(info + 12, (uint32_t)lfb_fmt);
    wr32(info + 16, 0);
    if (gtrace) GTRACE("grLfbLock type %x buffer %u mode %x origin %u pipeline %u\n", ARG(0), ARG(1), ARG(2), ARG(3), ARG(4));
    RET(c, 6, 1);
}
F(grLfbUnlock) {
    if (lfb_locked_write && (ARG(0) & 1)) {
        lfb_locked_write = 0;
        uint32_t *px = calloc((size_t)game_w * game_h, 4);
        int any = 0;
        for (int y = 0; y < game_h; y++) {
            const uint16_t *now = (const uint16_t *)(M + lfb_buf + (uint32_t)y * lfb_stride);
            const uint16_t *was = (const uint16_t *)((const uint8_t *)lfb_before + (size_t)y * lfb_stride);
            for (int x = 0; x < game_w; x++)
                if (now[x] != was[x]) {
                    int ok;
                    px[y * game_w + x] = from_src((const uint8_t *)&now[x], lfb_fmt == 2 ? 2 : lfb_fmt == 1 ? 1 : 0, &ok) | 0xff000000u;
                    any = 1;
                }
        }
        if (any) add_lfb(0, 0, game_w, game_h, px);
        else free(px);
        /* the front buffer (NFS III's movies write each picture there and never swap): shown at once */
        if (any && ARG(1) == 0) {
            start_drawing();
            if (use_gpu) hand_over();
            else {
                draw_list();
                present_target();
                free_lfb_ops();
                list.nops = 0;
            }
        }
    }
    RET(c, 2, 1);
}
static void lfb_write(int x, int y, int fmt, int w, int h, uint32_t stride, uint32_t data) {
    int bpp = fmt >= 4 && fmt <= 5 ? 4 : 2;
    lfb_mirror = 0;
    uint32_t *px = malloc((size_t)w * h * 4);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int ok;
            uint32_t v = from_src(M + data + (uint32_t)j * stride + (uint32_t)(i * bpp), fmt, &ok);
            px[j * w + i] = ok ? v | (fmt == 2 && !(v >> 24) ? 0 : 0xff000000u) : 0;
        }
    add_lfb(x, y, w, h, px);
    if (gtrace >= 2) GTRACE("grLfbWriteRegion %d,%d %dx%d fmt %d\n", x, y, w, h, fmt);
}
/* grLfbWriteRegion(buffer, x, y, src format, w, h, stride, data) */
F(grLfbWriteRegion) {
    lfb_write((int)ARG(1), (int)ARG(2), (int)ARG(3), (int)ARG(4), (int)ARG(5), ARG(6), ARG(7));
    RET(c, 8, 1);
}
F(grLfbReadRegion) {
    read_back(ARG(6), ARG(5), (int)ARG(1), (int)ARG(2), (int)ARG(3), (int)ARG(4));
    RET(c, 7, 1);
}

/* ---- Glide 3 (glide3x.dll). LODs are log2 sizes (8: 256 .. 0: 1) and aspects log2 ratios (3: 8x1 .. -3: 1x8); the
 * Glide 2 encodings are 8 - lod and 3 - aspect. GrTexInfo is laid out as in Glide 2. */
static int lod2(uint32_t l3) { return 8 - (int)l3; }
static int aspect2(uint32_t a3) { return 3 - (int)(int32_t)a3; }
F(g3GlideInit) { glide3 = 1; grGlideInit(c); }
F(g3SstWinOpen) { glide3 = 1; grSstWinOpen(c); }
F(g3SstWinClose) { RET(c, 1, 1); }
F(g3Finish) { RET(c, 0, 0); }
F(g3ErrorSetCallback) { RET(c, 1, 0); }
F(g3EnableDisable) { RET(c, 1, 0); }       /* AA ordering, mipmap dither, passthru, splash, smoothing: nothing to do */
F(g3CoordinateSpace) {
    if (ARG(0) != 0) x86_log("[glide] grCoordinateSpace %u: only window coordinates are drawn\n", ARG(0));
    RET(c, 1, 0);
}
F(g3VertexLayout) {
    uint32_t param = ARG(0), on = ARG(2);
    int off = on ? (int)ARG(1) : -1;
    switch (param) {
    case 0x01: lay.xy = on ? off : 0; break;
    case 0x02: lay.z = off; break;
    case 0x04: lay.q = off; break;
    case 0x10: lay.a = off; break;
    case 0x20: lay.rgb = off; break;
    case 0x30: lay.pargb = off; break;
    case 0x40: lay.st0 = off; break;
    case 0x50: lay.q0 = off; break;
    default: if (on) x86_log("[glide] grVertexLayout %x at %d: not used\n", param, off); break;
    }
    GTRACE("grVertexLayout %x %d %u\n", param, (int)ARG(1), on);
    RET(c, 3, 0);
}
/* GR_FOG_WITH_TABLE_ON_FOGCOORD_EXT 1 and ON_Q 2: the table (by w); ITERATED_Z 3: none; ITERATED_ALPHA_EXT 4: the
 * Glide 2 iterated-alpha mode 1. MULT2 / ADD2 (0x100 / 0x200) as in Glide 2. */
F(g3FogMode) {
    uint32_t m = ARG(0) & 0xff, mode = m == 1 || m == 2 ? 2 : m == 4 ? 1 : 0;
    cur.fog_mode = (uint8_t)mode;
    dirty = 1;
    GTRACE("grFogMode %x\n", ARG(0));
    RET(c, 1, 0);
}
F(g3TexCalcMemRequired) { RET(c, 4, mem_required(lod2(ARG(0)), lod2(ARG(1)), aspect2(ARG(2)), (int)ARG(3))); }
F(g3TexDownloadMipMap) {
    uint32_t info = ARG(3);
    tex_download(ARG(1), lod2(rd32(info)), lod2(rd32(info + 4)), aspect2(rd32(info + 8)), (int)rd32(info + 12), rd32(info + 16));
    RET(c, 4, 0);
}
/* (tmu, start, this lod, large lod, aspect, format, even/odd, data, first row, last row): data holds the first row */
F(g3TexDownloadMipMapLevelPartial) {
    uint32_t start = ARG(1), data = ARG(7);
    int lod = lod2(ARG(2)), large = lod2(ARG(3)), aspect = aspect2(ARG(4)), fmt = (int)ARG(5);
    int t0 = (int)ARG(8), t1 = (int)ARG(9), w, h;
    uint32_t a = start;
    for (int l = large; l < lod; l++) a += level_bytes(l, aspect, fmt);
    lod_dims(lod, aspect, &w, &h);
    uint32_t row = (uint32_t)(w * texel_bytes(fmt)), lo = a + (uint32_t)t0 * row, n = (uint32_t)(t1 - t0 + 1) * row;
    if (t0 >= 0 && t1 >= t0 && lo + n <= TMEM_SIZE) {
        memcpy(tmem + lo, M + data, n);
        tex_invalidate(lo, lo + n);
        if (src_set && src_start < lo + n && lo < src_start + 1) { cur.tex = NULL; dirty = 1; }
    }
    if (gtrace >= 2) GTRACE("grTexDownloadMipMapLevelPartial at %x: lod %d of %d aspect %d fmt %d rows %d..%d\n", start, lod, large, aspect, fmt, t0, t1);
    RET(c, 10, 0);
}
F(g3TexSource) {
    uint32_t info = ARG(3);
    tex_source(ARG(1), (uint32_t)lod2(rd32(info)), (uint32_t)lod2(rd32(info + 4)), (uint32_t)aspect2(rd32(info + 8)), rd32(info + 12));
    RET(c, 4, 0);
}
F(g3TexDownloadTable) { tex_table(ARG(0), ARG(1)); RET(c, 2, 0); }
/* (buffer, x, y, src format, w, h, pixel pipeline, stride, data) */
F(g3LfbWriteRegion) {
    lfb_write((int)ARG(1), (int)ARG(2), (int)ARG(3), (int)ARG(4), (int)ARG(5), ARG(7), ARG(8));
    RET(c, 9, 1);
}
F(g3GammaCorrectionRGB) {
    float g = (argf(c, 0) + argf(c, 1) + argf(c, 2)) / 3.0f;
    gamma_value = g < 0.3f ? 1.0f : g;
    GTRACE("guGammaCorrectionRGB %g %g %g\n", argf(c, 0), argf(c, 1), argf(c, 2));
    RET(c, 3, 0);
}
/* grGet(pname, length in bytes, params): the bytes written, 0 for an unknown name or a wrong length (as a Voodoo 2
 * with one TMU, 4 MB frame buffer and 4 MB texture memory) */
F(g3Get) {
    uint32_t pn = ARG(0), len = ARG(1), p = ARG(2);
    int32_t v[4] = {0};
    uint32_t n = 4;
    switch (pn) {
    case 0x01: v[0] = 16; break;                                         /* BITS_DEPTH */
    case 0x02: v[0] = 5; v[1] = 6; v[2] = 5; v[3] = 0; n = 16; break;    /* BITS_RGBA */
    case 0x04: v[0] = 64; break;                                         /* FOG_TABLE_ENTRIES */
    case 0x05: v[0] = 32; break;                                         /* GAMMA_TABLE_ENTRIES */
    case 0x06: v[0] = 1024; break;                                       /* GLIDE_STATE_SIZE */
    case 0x07: v[0] = 128; break;                                        /* GLIDE_VERTEXLAYOUT_SIZE */
    case 0x08: v[0] = 0; break;                                          /* IS_BUSY */
    case 0x09: v[0] = 1; break;                                          /* LFB_PIXEL_PIPE */
    case 0x0a: v[0] = 256; break;                                        /* MAX_TEXTURE_SIZE */
    case 0x0b: v[0] = 3; break;                                          /* MAX_TEXTURE_ASPECT_RATIO */
    case 0x0c: v[0] = 4 << 20; break;                                    /* MEMORY_FB */
    case 0x0d: v[0] = (int32_t)TMEM_SIZE; break;                         /* MEMORY_TMU */
    case 0x0e: v[0] = 0; break;                                          /* MEMORY_UMA */
    case 0x0f: v[0] = 1; break;                                          /* NUM_BOARDS */
    case 0x10: v[0] = 0; break;                                          /* NON_POWER_OF_TWO_TEXTURES */
    case 0x11: v[0] = 1; break;                                          /* NUM_FB */
    case 0x12: v[0] = 8; break;                                          /* NUM_SWAP_HISTORY_BUFFER */
    case 0x13: v[0] = 1; break;                                          /* NUM_TMU */
    case 0x14: v[0] = 0; break;                                          /* PENDING_BUFFERSWAPS */
    case 0x15: v[0] = 2; break;                                          /* REVISION_FB */
    case 0x16: v[0] = 1; break;                                          /* REVISION_TMU */
    case 0x23: v[0] = 1; break;                                          /* SUPPORTS_PASSTHRU */
    case 0x24: v[0] = 8; break;                                          /* TEXTURE_ALIGN */
    case 0x26: v[2] = game_w; v[3] = game_h; n = 16; break;              /* VIEWPORT */
    case 0x27: v[0] = 0; v[1] = 0xffff; n = 8; break;                    /* WDEPTH_MIN_MAX */
    case 0x28: v[0] = 0xffff; v[1] = 0; n = 8; break;                    /* ZDEPTH_MIN_MAX */
    case 0x2a: v[0] = 8; break;                                          /* BITS_GAMMA */
    default: n = 0; break;
    }
    if (!p || len != n) n = 0;
    for (uint32_t k = 0; k < n / 4; k++) wr32(p + 4 * k, (uint32_t)v[k]);
    GTRACE("grGet %x %u -> %u (%d)\n", pn, len, n, v[0]);
    RET(c, 3, n);
}
F(g3GetString) {
    static uint32_t str[5];
    static const char *const text[5] = {"", "Voodoo2", "Glide", "3Dfx Interactive", "3.0"};
    uint32_t k = ARG(0) - 0xa0;
    if (k >= 5) { RET(c, 1, 0); return; }
    if (!str[k]) { str[k] = x86_alloc(32, 4); snprintf(gstr(str[k]), 32, "%s", text[k]); }
    RET(c, 1, str[k]);
}
/* grGetProcAddress: the board's extensions (VEG's NFS III renderer asks): none */
F(g3GetProcAddress) {
    GTRACE("grGetProcAddress \"%s\" -> none\n", gstr(ARG(0)));
    RET(c, 1, 0);
}
/* GrResolution: resolution, refresh, colour buffers, aux buffers. The template's fields or 0xffffffff (any); the
 * answer's size in bytes, the entries written when output is set. 60 Hz, two colour buffers and one aux buffer. */
F(g3QueryResolutions) {
    /* 640x480 800x600 960x720 856x480 (16:9) 1024x768 1280x1024 1600x1200 */
    static const uint32_t res[] = {7, 8, 9, 10, 12, 13, 14};
    uint32_t t = ARG(0), out = ARG(1), n = 0;
    uint32_t tr = rd32(t), tf = rd32(t + 4), tc = rd32(t + 8), ta = rd32(t + 12);
    for (size_t k = 0; k < sizeof res / sizeof res[0]; k++) {
        if (tr != 0xffffffffu && tr != res[k]) continue;
        if (tf != 0xffffffffu && tf != 0) continue;
        uint32_t cb = tc == 0xffffffffu ? 2 : tc, ab = ta == 0xffffffffu ? 1 : ta;
        if (cb < 1 || cb > 3 || ab > 1) continue;
        if (out) { wr32(out + n, res[k]); wr32(out + n + 4, 0); wr32(out + n + 8, cb); wr32(out + n + 12, ab); }
        n += 16;
    }
    GTRACE("grQueryResolutions %x %x %x %x -> %u bytes\n", tr, tf, tc, ta, n);
    RET(c, 2, n);
}

#define E(name, n) {"glide2x.dll!_" #name "@" #n, name}
static const Win32Export exports[] = {
    E(grGlideInit, 0), E(grGlideShutdown, 0), E(grGlideGetVersion, 4), E(grSstQueryHardware, 4), E(grSstSelect, 4),
    E(grSstWinOpen, 28), E(grSstWinClose, 0), E(grSstIdle, 0), E(grSstIsBusy, 0), E(grSstStatus, 0),
    E(grBufferClear, 12), E(grBufferSwap, 4), E(grRenderBuffer, 4), E(grClipWindow, 16),
    E(grColorCombine, 20), E(grAlphaCombine, 20), E(grTexCombine, 28), E(grTexCombineFunction, 8), E(grAlphaBlendFunction, 16),
    E(grAlphaTestFunction, 4), E(grAlphaTestReferenceValue, 4), E(grChromakeyMode, 4), E(grChromakeyValue, 4),
    E(grConstantColorValue, 4), E(grCullMode, 4), E(grDepthBufferMode, 4), E(grDepthBufferFunction, 4),
    E(grDepthMask, 4), E(grDepthBiasLevel, 4), E(grColorMask, 8), E(grDitherMode, 4), E(grFogMode, 4),
    E(grFogColorValue, 4), E(grFogTable, 4), E(guFogGenerateExp, 8), E(grGammaCorrectionValue, 4),
    E(grTexMinAddress, 4), E(grTexMaxAddress, 4), E(grTexCalcMemRequired, 16), E(grTexDownloadMipMap, 16),
    E(grTexSource, 16), E(grTexDownloadTable, 12), E(grTexFilterMode, 12), E(grTexClampMode, 12),
    E(grTexMipMapMode, 12), E(grDrawTriangle, 12), E(grDrawLine, 8), E(grDrawPoint, 4),
    E(grSstQueryBoards, 4), E(grSstVRetraceOn, 0), E(grSstControl, 4), E(grSstScreenWidth, 0),
    E(grSstScreenHeight, 0), E(grBufferNumPending, 0), E(grHints, 8), E(grTexLodBiasValue, 8),
    E(grAADrawTriangle, 24), {"glide2x.dll!_grAADrawLine@8", grDrawLine},
    E(grLfbLock, 24), E(grLfbUnlock, 8), E(grLfbWriteRegion, 32), E(grLfbReadRegion, 28),
    {NULL, NULL},
};

#define E3(name, n) {"glide3x.dll!_" #name "@" #n, name}
#define G3(name, n, fn) {"glide3x.dll!_" #name "@" #n, fn}
static const Win32Export exports3[] = {
    G3(grGlideInit, 0, g3GlideInit), E3(grGlideShutdown, 0), E3(grSstSelect, 4), G3(grSstWinOpen, 28, g3SstWinOpen),
    G3(grSstWinClose, 4, g3SstWinClose), E3(grBufferClear, 12), E3(grBufferSwap, 4), E3(grRenderBuffer, 4),
    E3(grClipWindow, 16), E3(grColorCombine, 20), E3(grAlphaCombine, 20), E3(grTexCombine, 28),
    E3(grAlphaBlendFunction, 16), E3(grAlphaTestFunction, 4), E3(grAlphaTestReferenceValue, 4), E3(grChromakeyMode, 4),
    E3(grChromakeyValue, 4), E3(grConstantColorValue, 4), E3(grCullMode, 4), E3(grDepthBufferMode, 4),
    E3(grDepthBufferFunction, 4), E3(grDepthMask, 4), E3(grDepthBiasLevel, 4), E3(grColorMask, 8), E3(grDitherMode, 4),
    G3(grFogMode, 4, g3FogMode), E3(grFogColorValue, 4), E3(grFogTable, 4), E3(grTexMinAddress, 4), E3(grTexMaxAddress, 4),
    G3(grTexCalcMemRequired, 16, g3TexCalcMemRequired), G3(grTexDownloadMipMap, 16, g3TexDownloadMipMap),
    G3(grTexDownloadMipMapLevelPartial, 40, g3TexDownloadMipMapLevelPartial), G3(grTexSource, 16, g3TexSource),
    G3(grTexDownloadTable, 8, g3TexDownloadTable), E3(grTexFilterMode, 12), E3(grTexClampMode, 12),
    E3(grTexMipMapMode, 12), E3(grTexLodBiasValue, 8), E3(grDrawTriangle, 12), E3(grAADrawTriangle, 24),
    E3(grDrawLine, 8), E3(grDrawPoint, 4), E3(grLfbLock, 24), E3(grLfbUnlock, 8), G3(grLfbWriteRegion, 36, g3LfbWriteRegion),
    E3(grLfbReadRegion, 28), G3(grFinish, 0, g3Finish), G3(grErrorSetCallback, 4, g3ErrorSetCallback),
    G3(grEnable, 4, g3EnableDisable), G3(grDisable, 4, g3EnableDisable), G3(grCoordinateSpace, 4, g3CoordinateSpace),
    G3(grVertexLayout, 12, g3VertexLayout), G3(grGet, 12, g3Get), G3(grGetString, 4, g3GetString),
    G3(grGetProcAddress, 4, g3GetProcAddress),
    G3(grQueryResolutions, 8, g3QueryResolutions), G3(guGammaCorrectionRGB, 12, g3GammaCorrectionRGB),
    {NULL, NULL},
};

void glide_init(void) { win32_register(exports); win32_register(exports3); }

/* ---- the overlay's Glide rows (GPU path; settings.ini keys anisotropic, msaa, cutout_edges) */
volatile int glide_opt_aniso = 1, glide_opt_msaa = 1, glide_opt_smooth = 0;
static const char *const k_aniso[] = { "Off", "2x", "4x", "8x", "16x" };
static const char *const k_aniso_v[] = { "1", "2", "4", "8", "16" };
static const char *const k_msaa[] = { "Off", "2x", "4x" };
static const char *const k_msaa_v[] = { "1", "2", "4" };
static const char *const k_edges[] = { "Original", "Smooth" };
static const char *const k_edges_v[] = { "0", "1" };
static void env_set(const char *k, const char *v, int at_start) { setenv(k, v, !at_start); }
static void apply_aniso(int c, int at_start) { env_set("NFSPC_ANISO", k_aniso_v[c], at_start); }
static void apply_msaa(int c, int at_start) { env_set("NFSPC_MSAA", k_msaa_v[c], at_start); }
static void apply_edges(int c, int at_start) { env_set("NFSPC_CUTOUT_EDGES", k_edges_v[c], at_start); }
/* the environment is the truth after settings.ini (a variable set by hand wins at start): read it at every change */
static void read_opts(void) {
    const char *v;
    if ((v = getenv("NFSPC_ANISO"))) glide_opt_aniso = atoi(v) > 1 ? atoi(v) : 1;
    if ((v = getenv("NFSPC_MSAA"))) glide_opt_msaa = atoi(v) > 1 ? atoi(v) : 1;
    if ((v = getenv("NFSPC_CUTOUT_EDGES"))) glide_opt_smooth = atoi(v) != 0;
}
static void apply_aniso_r(int c, int s) { apply_aniso(c, s); read_opts(); }
static void apply_msaa_r(int c, int s) { apply_msaa(c, s); read_opts(); }
static void apply_edges_r(int c, int s) { apply_edges(c, s); read_opts(); }

void glide_add_rows(void) {
    static const OverlayOption rows[] = {
        { .page = "Graphics", .label = "Anisotropic Filtering",
          .help = "Keeps road and wall textures sharp at a low angle (more texture taps along the view; the game's own filter "
          "is used where a texture is not seen at an angle). Costs GPU time at 4x.",
          .where = "Distant road and walls in races: at once.", .choices = k_aniso, .n = 5, .key = "anisotropic",
          .values = k_aniso_v, .apply = apply_aniso_r },
        { .page = "Graphics", .label = "Anti-Aliasing (MSAA)",
          .help = "Smooths the edges of the 3D's polygons (several samples a pixel, at no change of the game's look inside them). "
          "With Cut-out Edges Smooth, tree and fence outlines are smoothed too. Costs GPU time at 3x-4x.",
          .where = "Polygon edges in races: at once.", .choices = k_msaa, .n = 3, .key = "msaa", .values = k_msaa_v,
          .apply = apply_msaa_r },
        { .page = "Graphics", .label = "Cut-out Edges",
          .help = "Trees, fences and signs cut out of their textures by a key colour. Original: the edge steps along the "
          "texture's pixels, as on the Voodoo card, and the key colour can fringe it. Smooth: the edge follows the "
          "texture's filtered outline, with no fringe.",
          .where = "Trees and fences in races: at once.", .choices = k_edges, .n = 2, .def = 0, .key = "cutout_edges",
          .values = k_edges_v, .apply = apply_edges_r },
    };
    for (unsigned i = 0; i < sizeof rows / sizeof rows[0]; i++) host_add_option(&rows[i]);
    read_opts();
}
