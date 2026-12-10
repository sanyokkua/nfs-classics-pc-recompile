/* SPDX-License-Identifier: GPL-3.0-or-later
 * DirectSound 3 (dsound.dll!DirectSoundCreate) on the host mixer.
 *
 * Secondary buffers keep their samples in guest memory (x86_alloc), so Lock hands out guest pointers. The mixer runs on
 * the host audio thread, reads guest memory directly (never takes the guest lock) and is guarded by its own mutex.
 * winmm.c (waveOut) plays through the same mixer via win32_audio_add_source().
 *
 * Guest structure offsets (32-bit Windows layouts):
 *   WAVEFORMATEX: wFormatTag 0 (u16), nChannels 2 (u16), nSamplesPerSec 4, nAvgBytesPerSec 8, nBlockAlign 12 (u16),
 *                 wBitsPerSample 14 (u16), cbSize 16 (u16)
 *   DSBUFFERDESC: dwSize 0, dwFlags 4, dwBufferBytes 8, dwReserved 12, lpwfxFormat 16
 *   DSBCAPS:      dwSize 0, dwFlags 4, dwBufferBytes 8, dwUnlockTransferRate 12, dwPlayCpuOverhead 16
 *   DSCAPS:       dwSize 0, dwFlags 4, dwMinSecondarySampleRate 8, dwMaxSecondarySampleRate 12, dwPrimaryBuffers 16,
 *                 dwMaxHwMixingAllBuffers 20, ...StaticBuffers 24, ...StreamingBuffers 28, dwFreeHwMixingAll 32, ... */
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include "win32.h"
#include "../host/host.h"

#define DS_OK 0u
#define DSERR_ALLOCATED 0x8878000Au
#define DSERR_INVALIDPARAM 0x80070057u
#define DSERR_INVALIDCALL 0x88780032u
#define DSERR_BADFORMAT 0x88780064u
#define DSERR_ALREADYINIT 0x88780082u
#define DSERR_UNSUPPORTED 0x80004001u

#define DSBCAPS_PRIMARYBUFFER 0x1u
#define DSBPLAY_LOOPING 0x1u
#define DSBSTATUS_PLAYING 0x1u
#define DSBSTATUS_LOOPING 0x4u
#define DSBLOCK_FROMWRITECURSOR 0x1u
#define DSBLOCK_ENTIREBUFFER 0x2u

/* ---- the mixer */
typedef void (*MixSourceFn)(int32_t *acc, int frames, void *user);   /* adds stereo s16-scale samples to acc */

typedef struct { uint32_t addr, size; int refs; } Data;

typedef struct Buf {
    int primary, refs, dead, inlist;
    Data *d;
    uint32_t flags;
    int ch, bits, rate;
    int vol, pan;
    uint32_t freq;                               /* 0 = the format's own rate */
    int playing, looping;
    double pos;                                  /* in source frames */
    /* NFSPC_AUDIO_LOG: a streamed buffer's frames written (sequential Locks) and played, and played-but-not-written */
    double played;
    uint64_t written, stale;
    uint32_t next_off;
    int streamed;
    uint32_t last_play;                          /* the play cursor last reported to the game */
    void *owner;                                 /* the IDirectSound that made it */
} Buf;

#define MAXBUFS 256
#define MAXSRC 8
static pthread_mutex_t mix_mu = PTHREAD_MUTEX_INITIALIZER;
static Buf *mixbufs[MAXBUFS];
static int nmixbufs;
static struct { MixSourceFn fn; void *user; } sources[MAXSRC];
static int nsources, audio_started;
static int audio_log = -1;
static int pull_max, pull_n;                     /* mixer pulls (frames) since the last audio log line; mix_mu */

static inline int blk(const Buf *b) { return b->ch * (b->bits / 8); }

static inline float fetch(const Buf *b, uint32_t idx, int c) {
    const uint8_t *p = M + b->d->addr + idx * (uint32_t)blk(b);
    if (b->bits == 8) return (float)(((int)p[c]) - 128) * 256.0f;
    int16_t s;
    memcpy(&s, p + 2 * c, 2);
    return (float)s;
}

static void mix_buf(Buf *b, int32_t *acc, int frames) {
    if (!b->playing || !b->d || !b->d->size) return;
    uint32_t nframes = b->d->size / (uint32_t)blk(b);
    if (!nframes) return;
    double step = (double)(b->freq ? b->freq : (uint32_t)b->rate) / 44100.0;
    float g = powf(10.0f, (float)b->vol / 2000.0f), gl = g, gr = g;
    if (b->pan > 0) gl *= powf(10.0f, -(float)b->pan / 2000.0f);
    if (b->pan < 0) gr *= powf(10.0f, (float)b->pan / 2000.0f);
    int stereo = b->ch == 2;
    double played0 = b->played;
    for (int i = 0; i < frames; i++) {
        if (b->pos >= nframes) {
            if (b->looping) b->pos = fmod(b->pos, (double)nframes);
            else { b->playing = 0; b->pos = 0; return; }
        }
        uint32_t i0 = (uint32_t)b->pos, i1 = i0 + 1;
        float fr = (float)(b->pos - i0);
        if (i1 >= nframes) i1 = b->looping ? 0 : i0;
        float l = fetch(b, i0, 0), r = stereo ? fetch(b, i0, 1) : l;
        float l1 = fetch(b, i1, 0), r1 = stereo ? fetch(b, i1, 1) : l1;
        l += (l1 - l) * fr;
        r += (r1 - r) * fr;
        acc[2 * i] += (int32_t)(l * gl);
        acc[2 * i + 1] += (int32_t)(r * gr);
        b->pos += step;
        b->played += step;
    }
    if (b->streamed && b->played > (double)b->written)
        b->stale += (uint64_t)(b->played - (played0 > (double)b->written ? played0 : (double)b->written));
}

static void mixer(int16_t *out, int frames, void *user) {
    (void)user;
    int32_t acc[2 * 1024];
    if (audio_log > 0) {
        pthread_mutex_lock(&mix_mu);
        if (frames > pull_max) pull_max = frames;
        pull_n++;
        pthread_mutex_unlock(&mix_mu);
    }
    while (frames > 0) {
        int n = frames > 1024 ? 1024 : frames;
        memset(acc, 0, sizeof(int32_t) * 2 * (size_t)n);
        pthread_mutex_lock(&mix_mu);
        for (int k = 0; k < nmixbufs; k++) mix_buf(mixbufs[k], acc, n);
        for (int k = 0; k < nsources; k++) sources[k].fn(acc, n, sources[k].user);
        pthread_mutex_unlock(&mix_mu);
        for (int i = 0; i < 2 * n; i++) out[i] = (int16_t)(acc[i] > 32767 ? 32767 : acc[i] < -32768 ? -32768 : acc[i]);
        out += 2 * n;
        frames -= n;
    }
}

static void audio_ensure(void) {
    if (audio_log < 0) audio_log = getenv("NFSPC_AUDIO_LOG") ? atoi(getenv("NFSPC_AUDIO_LOG")) : 0;
    pthread_mutex_lock(&mix_mu);
    int start = !audio_started;
    audio_started = 1;
    pthread_mutex_unlock(&mix_mu);
    if (start) host_audio_start(mixer, NULL);
}

/* used by winmm.c: fn runs on the audio thread with the mixer mutex held; keep it short */
void win32_audio_add_source(MixSourceFn fn, void *user) {
    pthread_mutex_lock(&mix_mu);
    if (nsources < MAXSRC) { sources[nsources].fn = fn; sources[nsources].user = user; nsources++; }
    pthread_mutex_unlock(&mix_mu);
    audio_ensure();
}

static void list_add(Buf *b) {
    pthread_mutex_lock(&mix_mu);
    if (!b->inlist && nmixbufs < MAXBUFS) { mixbufs[nmixbufs++] = b; b->inlist = 1; }
    else if (!b->inlist) x86_log("dsound: too many buffers\n");
    pthread_mutex_unlock(&mix_mu);
}

static void list_remove(Buf *b) {            /* caller holds mix_mu */
    for (int k = 0; k < nmixbufs; k++)
        if (mixbufs[k] == b) { mixbufs[k] = mixbufs[--nmixbufs]; break; }
    b->inlist = 0;
}

/* ---- IDirectSoundBuffer */
static Buf *B(X86 *c) { return com_host(ARG(0)); }

static uint32_t buf_obj_new(Buf *b);
static uint32_t buffer_vtbl;

static void b_AddRef(X86 *c) { Buf *b = B(c); TRACE("IDirectSoundBuffer::AddRef"); RET(c, 1, (uint32_t)++b->refs); }
static void b_Release(X86 *c) {
    Buf *b = B(c);
    TRACE("IDirectSoundBuffer::Release");
    if (--b->refs <= 0 && !b->dead) {
        b->dead = 1;
        pthread_mutex_lock(&mix_mu);
        list_remove(b);
        b->playing = 0;
        pthread_mutex_unlock(&mix_mu);
        if (b->d && --b->d->refs <= 0) { x86_free(b->d->addr); free(b->d); }
        pthread_mutex_lock(&mix_mu);
        b->d = NULL;
        pthread_mutex_unlock(&mix_mu);
        RET(c, 1, 0);
        return;
    }
    RET(c, 1, (uint32_t)(b->refs < 0 ? 0 : b->refs));
}
static void b_QueryInterface(X86 *c) {
    TRACE("IDirectSoundBuffer::QueryInterface");
    if (ARG(2)) wr32(ARG(2), 0);
    RET(c, 3, E_NOINTERFACE);
}
static void b_GetCaps(X86 *c) {
    Buf *b = B(c);
    uint32_t p = ARG(1);
    TRACE("IDirectSoundBuffer::GetCaps");
    if (!p || rd32(p) < 20) { RET(c, 2, DSERR_INVALIDPARAM); return; }
    wr32(p + 4, b->flags);
    wr32(p + 8, b->d ? b->d->size : 0);
    wr32(p + 12, 0);
    wr32(p + 16, 0);
    RET(c, 2, DS_OK);
}
uint32_t (*dsound_fill_interval_ms)(void);
static void cursors(Buf *b, uint32_t *play, uint32_t *write) {
    uint32_t size = b->d ? b->d->size : 0, bl = (uint32_t)blk(b);
    pthread_mutex_lock(&mix_mu);
    uint32_t p = (uint32_t)b->pos * bl, lead = 0;
    int playing = b->playing;
    pthread_mutex_unlock(&mix_mu);
    /* the write cursor: one mixer pull (the audio device's period) plus 15 ms ahead of the play cursor. A game writes
     * from there on (Porsche Unleashed 20 ms past it); with a fixed 10 ms one pull of 23 ms played past what it had
     * written, the last lap of its ring again (an echo, a piece repeating). */
    int period = host_audio_period();
    uint32_t lead_ms = (uint32_t)((period > 0 ? period : 1024) * 1000 / 44100) + 15;
    /* plus the game's own wait between fills: Porsche Unleashed sleeps 50 ms between fills while its menu movie plays
     * (16 kHz) and writes only 5 ms past the write cursor; with 21 ms the play cursor ran into its 400 ms old sound
     * every fill (the last clicks looping) */
    if (dsound_fill_interval_ms) lead_ms += dsound_fill_interval_ms();
    if (playing) lead = ((uint32_t)b->rate * lead_ms / 1000) * bl;
    if (size && lead > size / 2) lead = size / 2 / bl * bl;   /* never more than half the buffer */
    if (size && p >= size) p = 0;
    *play = p;
    *write = size ? (p + lead) % size : 0;
}
static void b_GetCurrentPosition(X86 *c) {
    Buf *b = B(c);
    uint32_t p, w;
    cursors(b, &p, &w);
    TRACE("IDirectSoundBuffer::GetCurrentPosition play=%u write=%u", p, w);
    b->last_play = p;
    if (ARG(1)) wr32(ARG(1), p);
    if (ARG(2)) wr32(ARG(2), w);
    RET(c, 3, DS_OK);
}
static void b_GetFormat(X86 *c) {
    Buf *b = B(c);
    uint32_t p = ARG(1), size = ARG(2), pw = ARG(3), n = size >= 18 ? 18 : 16;
    TRACE("IDirectSoundBuffer::GetFormat");
    if (p && size >= 16) {
        wr16(p, 1); wr16(p + 2, (uint16_t)b->ch); wr32(p + 4, (uint32_t)b->rate);
        wr32(p + 8, (uint32_t)(b->rate * blk(b))); wr16(p + 12, (uint16_t)blk(b)); wr16(p + 14, (uint16_t)b->bits);
        if (n == 18) wr16(p + 16, 0);
    } else n = 0;
    if (pw) wr32(pw, n);
    RET(c, 4, DS_OK);
}
static void b_GetVolume(X86 *c) { Buf *b = B(c); TRACE("IDirectSoundBuffer::GetVolume"); if (ARG(1)) wr32(ARG(1), (uint32_t)b->vol); RET(c, 2, DS_OK); }
static void b_GetPan(X86 *c) { Buf *b = B(c); TRACE("IDirectSoundBuffer::GetPan"); if (ARG(1)) wr32(ARG(1), (uint32_t)b->pan); RET(c, 2, DS_OK); }
static void b_GetFrequency(X86 *c) {
    Buf *b = B(c);
    TRACE("IDirectSoundBuffer::GetFrequency");
    if (ARG(1)) wr32(ARG(1), b->freq ? b->freq : (uint32_t)b->rate);
    RET(c, 2, DS_OK);
}
static void b_GetStatus(X86 *c) {
    Buf *b = B(c);
    TRACE("IDirectSoundBuffer::GetStatus");
    pthread_mutex_lock(&mix_mu);
    uint32_t s = b->playing ? DSBSTATUS_PLAYING | (b->looping ? DSBSTATUS_LOOPING : 0) : 0;
    pthread_mutex_unlock(&mix_mu);
    if (ARG(1)) wr32(ARG(1), s);
    RET(c, 2, DS_OK);
}
static void b_Initialize(X86 *c) { TRACE("IDirectSoundBuffer::Initialize"); RET(c, 3, DSERR_ALREADYINIT); }
/* NFSPC_AUDIO_LOG=1: a looping buffer the game fills in order (its own mixer's stream) is followed: frames written
 * by its Locks against frames the mixer has played. Once a second: the smallest and the mean lead (written - played)
 * at the game's Locks in ms, frames played that were not written yet (stale: the last lap's sound again), and the
 * mixer's pulls (count, largest in frames at 44.1 kHz). */
static void stream_account(Buf *b, uint32_t off, uint32_t bytes) {
    static uint64_t t0; static double lead_min = 1e9, lead_sum, ahead_max; static int lead_n; static uint64_t stale0;
    uint32_t bl = (uint32_t)blk(b), size = b->d->size;
    pthread_mutex_lock(&mix_mu);
    if (!b->streamed) { if (off == 0 && bytes == size) {
        b->streamed = 1; b->written = 0; b->next_off = 0;   /* the full Lock clears; the stream starts at 0 */
        x86_log("[audio] stream buffer %u bytes, %d Hz, %d ch, %d bit (%.1f ms)\n", size, b->rate, b->ch, b->bits,
                size / bl * 1000.0 / b->rate);
    } }
    else if (off == b->next_off) {
        double lead = ((double)b->written - b->played) * 1000.0 / (double)(b->freq ? b->freq : (uint32_t)b->rate);
        if (lead < lead_min) lead_min = lead;
        double ahead = (double)((off + bytes + size - b->last_play) % size / bl) * 1000.0 / b->rate;
        if (ahead > ahead_max) ahead_max = ahead;
        lead_sum += lead; lead_n++;
        b->written += bytes / bl;
        b->next_off = (off + bytes) % size;
    } else if (bytes != size) x86_log("[audio] buffer %p: Lock at %u, expected %u\n", (void *)b, off, b->next_off);
    uint64_t stale = b->stale;
    int pm = pull_max, pn = pull_n;
    pthread_mutex_unlock(&mix_mu);
    uint64_t now = host_ticks_ns();
    if (!t0) t0 = now;
    if (b->streamed && now - t0 >= 1000000000ull) {
        x86_log("[audio] stream lead min %.1f mean %.1f ms (%d locks, end of lock up to %.1f ms past the play cursor), "
                "stale %llu frames (+%llu), pulls %d max %d\n",
                lead_min, lead_n ? lead_sum / lead_n : 0.0, lead_n, ahead_max, (unsigned long long)stale,
                (unsigned long long)(stale - stale0), pn, pm);
        t0 = now; lead_min = 1e9; lead_sum = 0; ahead_max = 0; lead_n = 0; stale0 = stale;
        pthread_mutex_lock(&mix_mu); pull_max = 0; pull_n = 0; pthread_mutex_unlock(&mix_mu);
    }
}

static void lock_copy(uint32_t addr, uint32_t len);
static void b_Lock(X86 *c) {
    Buf *b = B(c);
    uint32_t off = ARG(1), bytes = ARG(2), pp1 = ARG(3), pb1 = ARG(4), pp2 = ARG(5), pb2 = ARG(6), flags = ARG(7);
    TRACE("IDirectSoundBuffer::Lock off=%u bytes=%u flags=%x", off, bytes, flags);
    if (b->primary || !b->d) { RET(c, 8, DSERR_INVALIDCALL); return; }
    uint32_t size = b->d->size;
    if (flags & DSBLOCK_ENTIREBUFFER) { off = 0; bytes = size; }
    else if (flags & DSBLOCK_FROMWRITECURSOR) { uint32_t p, w; cursors(b, &p, &w); off = w; }
    if (off >= size || bytes > size) { RET(c, 8, DSERR_INVALIDPARAM); return; }
    uint32_t l1 = size - off < bytes ? size - off : bytes, l2 = bytes - l1;
    if (audio_log > 0) stream_account(b, off, bytes);
    if (audio_log > 1) lock_copy(b->d->addr + off, l1);
    if (pp1) wr32(pp1, b->d->addr + off);
    if (pb1) wr32(pb1, l1);
    if (pp2) wr32(pp2, l2 ? b->d->addr : 0);
    if (pb2) wr32(pb2, l2);
    RET(c, 8, DS_OK);
}
static void b_Play(X86 *c) {
    Buf *b = B(c);
    TRACE("IDirectSoundBuffer::Play flags=%x", ARG(3));
    pthread_mutex_lock(&mix_mu);
    b->playing = 1;
    b->looping = (ARG(3) & DSBPLAY_LOOPING) != 0;
    pthread_mutex_unlock(&mix_mu);
    RET(c, 4, DS_OK);
}
static void b_SetCurrentPosition(X86 *c) {
    Buf *b = B(c);
    TRACE("IDirectSoundBuffer::SetCurrentPosition %u", ARG(1));
    if (b->d && ARG(1) < b->d->size) {
        pthread_mutex_lock(&mix_mu);
        b->pos = (double)(ARG(1) / (uint32_t)blk(b));
        pthread_mutex_unlock(&mix_mu);
    }
    RET(c, 2, DS_OK);
}
static void b_SetFormat(X86 *c) {
    Buf *b = B(c);
    uint32_t p = ARG(1);
    TRACE("IDirectSoundBuffer::SetFormat");
    if (!b->primary) { RET(c, 2, DSERR_INVALIDCALL); return; }
    if (!p || rd16(p) != 1) { RET(c, 2, DSERR_BADFORMAT); return; }
    b->ch = rd16(p + 2); b->rate = (int)rd32(p + 4); b->bits = rd16(p + 14);
    RET(c, 2, DS_OK);
}
static void b_SetVolume(X86 *c) {
    Buf *b = B(c);
    int v = (int)ARG(1);
    TRACE("IDirectSoundBuffer::SetVolume %d", v);
    pthread_mutex_lock(&mix_mu);
    b->vol = v < -10000 ? -10000 : v > 0 ? 0 : v;
    pthread_mutex_unlock(&mix_mu);
    RET(c, 2, DS_OK);
}
static void b_SetPan(X86 *c) {
    Buf *b = B(c);
    int v = (int)ARG(1);
    TRACE("IDirectSoundBuffer::SetPan %d", v);
    pthread_mutex_lock(&mix_mu);
    b->pan = v < -10000 ? -10000 : v > 10000 ? 10000 : v;
    pthread_mutex_unlock(&mix_mu);
    RET(c, 2, DS_OK);
}
static void b_SetFrequency(X86 *c) {
    Buf *b = B(c);
    uint32_t f = ARG(1);
    TRACE("IDirectSoundBuffer::SetFrequency %u", f);
    if (f && (f < 100 || f > 100000)) { RET(c, 2, DSERR_INVALIDPARAM); return; }
    pthread_mutex_lock(&mix_mu);
    b->freq = f == (uint32_t)b->rate ? 0 : f;
    pthread_mutex_unlock(&mix_mu);
    RET(c, 2, DS_OK);
}
static void b_Stop(X86 *c) {
    Buf *b = B(c);
    TRACE("IDirectSoundBuffer::Stop");
    pthread_mutex_lock(&mix_mu);
    b->playing = 0;
    pthread_mutex_unlock(&mix_mu);
    RET(c, 1, DS_OK);
}
/* NFSPC_AUDIO_LOG=2: once a second, how many of the bytes the game's Locks handed out it changed (and left not zero)
 * before Unlock, and every buffer the mixer plays (a buffer nobody writes any more replays its content) */
static uint8_t lk_copy[65536];
static uint32_t lk_addr, lk_len;
static uint64_t lk_bytes, lk_changed, lk_t0, lk_nz;
static void lock_copy(uint32_t addr, uint32_t len) {
    lk_addr = addr; lk_len = len > sizeof lk_copy ? (uint32_t)sizeof lk_copy : len;
    memcpy(lk_copy, M + addr, lk_len);
}
static void b_Unlock(X86 *c) {
    TRACE("IDirectSoundBuffer::Unlock");
    if (audio_log > 1 && lk_len && ARG(1) == lk_addr) {
        uint32_t n = ARG(2) < lk_len ? ARG(2) : lk_len;
        for (uint32_t i = 0; i < n; i++) lk_changed += M[lk_addr + i] != lk_copy[i];
        for (uint32_t i = 0; i < n; i++) lk_nz += M[lk_addr + i] != 0;
        lk_bytes += n; lk_len = 0;
        uint64_t now = host_ticks_ns();
        if (!lk_t0) lk_t0 = now;
        if (now - lk_t0 >= 1000000000ull) {
            x86_log("[audio] written %llu bytes, %llu changed, %llu not zero\n", (unsigned long long)lk_bytes, (unsigned long long)lk_changed, (unsigned long long)lk_nz);
            lk_t0 = now; lk_bytes = lk_changed = lk_nz = 0;
            pthread_mutex_lock(&mix_mu);
            for (int k = 0; k < nmixbufs; k++) {
                Buf *q = mixbufs[k];
                uint64_t nz = 0;
                if (q->d) for (uint32_t i = 0; i < q->d->size; i++) nz += M[q->d->addr + i] != 0;
                x86_log("[audio]   buffer %d: %u bytes at %d Hz, playing %d, looping %d, %llu bytes not zero\n", k,
                        q->d ? q->d->size : 0, q->freq ? (int)q->freq : q->rate, q->playing, q->looping, (unsigned long long)nz);
            }
            pthread_mutex_unlock(&mix_mu);
        }
    }
    RET(c, 5, DS_OK);
}
static void b_Restore(X86 *c) { TRACE("IDirectSoundBuffer::Restore"); RET(c, 1, DS_OK); }

static const ComMethod buffer_methods[] = {
    {"QueryInterface", b_QueryInterface}, {"AddRef", b_AddRef}, {"Release", b_Release},
    {"GetCaps", b_GetCaps}, {"GetCurrentPosition", b_GetCurrentPosition}, {"GetFormat", b_GetFormat},
    {"GetVolume", b_GetVolume}, {"GetPan", b_GetPan}, {"GetFrequency", b_GetFrequency}, {"GetStatus", b_GetStatus},
    {"Initialize", b_Initialize}, {"Lock", b_Lock}, {"Play", b_Play}, {"SetCurrentPosition", b_SetCurrentPosition},
    {"SetFormat", b_SetFormat}, {"SetVolume", b_SetVolume}, {"SetPan", b_SetPan}, {"SetFrequency", b_SetFrequency},
    {"Stop", b_Stop}, {"Unlock", b_Unlock}, {"Restore", b_Restore},
};

static uint32_t buf_obj_new(Buf *b) {
    if (!buffer_vtbl) buffer_vtbl = com_vtable(buffer_methods, (int)(sizeof buffer_methods / sizeof *buffer_methods));
    return com_new(buffer_vtbl, 0, b);
}

/* ---- IDirectSound */
typedef struct { int refs; Buf *primary; } DS;

static void ds_AddRef(X86 *c) { DS *d = com_host(ARG(0)); TRACE("IDirectSound::AddRef"); RET(c, 1, (uint32_t)++d->refs); }
/* The last Release of a DirectSound object ends its buffers too: they go silent, as on Windows. NFS5 releases the
 * object (to start its sound again at another rate) without releasing its looping buffer; kept playing, the old buffer
 * repeated its last 400 ms under everything that followed (the menu click and the race-load and pause loops). */
static void ds_Release(X86 *c) {
    DS *d = com_host(ARG(0));
    TRACE("IDirectSound::Release");
    if (d->refs > 0 && --d->refs == 0) {
        pthread_mutex_lock(&mix_mu);
        for (int k = nmixbufs - 1; k >= 0; k--)
            if (mixbufs[k]->owner == d) { mixbufs[k]->playing = 0; list_remove(mixbufs[k]); }
        pthread_mutex_unlock(&mix_mu);
    }
    RET(c, 1, (uint32_t)d->refs);
}
static void ds_QueryInterface(X86 *c) {
    TRACE("IDirectSound::QueryInterface");
    if (ARG(2)) wr32(ARG(2), 0);
    RET(c, 3, E_NOINTERFACE);
}
static void ds_CreateSoundBuffer(X86 *c) {
    DS *d = com_host(ARG(0));
    uint32_t desc = ARG(1), pout = ARG(2);
    if (!desc || !pout || rd32(desc) < 20) { RET(c, 4, DSERR_INVALIDPARAM); return; }
    uint32_t flags = rd32(desc + 4), bytes = rd32(desc + 8), wfx = rd32(desc + 16);
    TRACE("IDirectSound::CreateSoundBuffer flags=%x bytes=%u", flags, bytes);
    Buf *b = calloc(1, sizeof *b);
    b->refs = 1; b->flags = flags; b->ch = 2; b->bits = 16; b->rate = 22050; b->owner = d;
    if (flags & DSBCAPS_PRIMARYBUFFER) {
        if (d->primary) {               /* only one primary buffer exists: share it */
            free(b);
            d->primary->refs++;
            wr32(pout, buf_obj_new(d->primary));
            RET(c, 4, DS_OK);
            return;
        }
        b->primary = 1;
        d->primary = b;
        wr32(pout, buf_obj_new(b));
        RET(c, 4, DS_OK);
        return;
    }
    if (!wfx || !bytes || rd16(wfx) != 1) { free(b); RET(c, 4, wfx && rd16(wfx) != 1 ? DSERR_BADFORMAT : DSERR_INVALIDPARAM); return; }
    b->ch = rd16(wfx + 2); b->rate = (int)rd32(wfx + 4); b->bits = rd16(wfx + 14);
    if ((b->ch != 1 && b->ch != 2) || (b->bits != 8 && b->bits != 16) || b->rate < 100) { free(b); RET(c, 4, DSERR_BADFORMAT); return; }
    uint32_t bl = (uint32_t)blk(b);
    bytes -= bytes % bl;
    if (!bytes) { free(b); RET(c, 4, DSERR_INVALIDPARAM); return; }
    b->d = calloc(1, sizeof *b->d);
    b->d->addr = x86_alloc(bytes, 16);
    b->d->size = bytes;
    b->d->refs = 1;
    if (b->bits == 8) memset(M + b->d->addr, 0x80, bytes);
    wr32(pout, buf_obj_new(b));
    list_add(b);
    audio_ensure();
    RET(c, 4, DS_OK);
}
static void ds_GetCaps(X86 *c) {
    uint32_t p = ARG(1), size = p ? rd32(p) : 0;
    TRACE("IDirectSound::GetCaps");
    if (!p || size < 52) { RET(c, 2, DSERR_INVALIDPARAM); return; }
    if (size > 96) size = 96;
    memset(M + p + 4, 0, size - 4);
    wr32(p + 4, 0x1 | 0x2 | 0x4 | 0x8 | 0x10 | 0x20 | 0x100 | 0x200 | 0x400 | 0x800); /* mono/stereo, 8/16 bit, continuous rate, emulated */
    wr32(p + 8, 4000);
    wr32(p + 12, 48000);
    wr32(p + 16, 1);
    RET(c, 2, DS_OK);
}
static void ds_DuplicateSoundBuffer(X86 *c) {
    uint32_t src = ARG(1), pout = ARG(2);
    TRACE("IDirectSound::DuplicateSoundBuffer");
    Buf *s = src ? com_host(src) : NULL;
    if (!s || !pout || s->primary || !s->d) { RET(c, 3, DSERR_INVALIDPARAM); return; }
    Buf *b = calloc(1, sizeof *b);
    *b = *s;
    b->refs = 1; b->dead = 0; b->inlist = 0; b->playing = 0; b->pos = 0;
    b->d->refs++;
    wr32(pout, buf_obj_new(b));
    list_add(b);
    RET(c, 3, DS_OK);
}
static void ds_SetCooperativeLevel(X86 *c) { TRACE("IDirectSound::SetCooperativeLevel hwnd=%x level=%u", ARG(1), ARG(2)); RET(c, 3, DS_OK); }
static void ds_Compact(X86 *c) { TRACE("IDirectSound::Compact"); RET(c, 1, DS_OK); }
static void ds_GetSpeakerConfig(X86 *c) { TRACE("IDirectSound::GetSpeakerConfig"); if (ARG(1)) wr32(ARG(1), 0x2 /* DSSPEAKER_STEREO */); RET(c, 2, DS_OK); }
static void ds_SetSpeakerConfig(X86 *c) { TRACE("IDirectSound::SetSpeakerConfig"); RET(c, 2, DS_OK); }
static void ds_Initialize(X86 *c) { TRACE("IDirectSound::Initialize"); RET(c, 2, DS_OK); }

static const ComMethod ds_methods[] = {
    {"QueryInterface", ds_QueryInterface}, {"AddRef", ds_AddRef}, {"Release", ds_Release},
    {"CreateSoundBuffer", ds_CreateSoundBuffer}, {"GetCaps", ds_GetCaps},
    {"DuplicateSoundBuffer", ds_DuplicateSoundBuffer}, {"SetCooperativeLevel", ds_SetCooperativeLevel},
    {"Compact", ds_Compact}, {"GetSpeakerConfig", ds_GetSpeakerConfig}, {"SetSpeakerConfig", ds_SetSpeakerConfig},
    {"Initialize", ds_Initialize},
};

static void api_DirectSoundCreate(X86 *c) {
    uint32_t pout = ARG(1);
    TRACE("DirectSoundCreate guid=%x out=%x", ARG(0), pout);
    if (!pout) { RET(c, 3, DSERR_INVALIDPARAM); return; }
    static uint32_t vtbl;
    if (!vtbl) vtbl = com_vtable(ds_methods, (int)(sizeof ds_methods / sizeof *ds_methods));
    DS *d = calloc(1, sizeof *d);
    d->refs = 1;
    wr32(pout, com_new(vtbl, 0, d));
    audio_ensure();
    RET(c, 3, DS_OK);
}

void win32_init_dsound(void) {
    static const Win32Export exports[] = {
        {"dsound.dll!DirectSoundCreate", api_DirectSoundCreate},
        {"dsound.dll!#1", api_DirectSoundCreate},           /* by ordinal (NFS High Stakes' EACSND.DLL) */
        {0, 0},
    };
    win32_register(exports);
}
