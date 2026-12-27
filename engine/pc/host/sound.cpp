// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The sound: the game's mixer, asked by SDL3's device, then the volume. Without a window a thread asks for it at the real rate.
#include <algorithm>
#include <cstdio>
#include <pthread.h>

#include "host_int.h"

namespace
{
host_mix_fn g_mix;
void *g_mix_user;
SDL_AudioStream *g_astream;
std::atomic<int> g_audio_period{0};

// A recording for tests: 44.1 kHz stereo, 16 bit, no length in its header (the run may be stopped at any time).
struct Recording
{
    FILE *f = nullptr;

    explicit Recording(const char *path)
    {
        static const uint8_t hdr[44] = { 'R','I','F','F',0xff,0xff,0xff,0x7f,'W','A','V','E','f','m','t',' ',16,0,0,0,
                                         1,0,2,0,0x44,0xac,0,0,0x10,0xb1,2,0,4,0,16,0,'d','a','t','a',0xff,0xff,
                                         0xff,0x7f };
        if (path && (f = fopen(path, "wb")))
            fwrite(hdr, 1, 44, f);
    }
    void Write(const int16_t *buf, int frames_n)
    {
        if (!f) return;
        fwrite(buf, 4, (size_t)frames_n, f);
        fflush(f);
    }
};

// PC_WAV (the mixer's output: a muted test run still records it), Master Volume and the two Mute rows, PC_WAV_OUT (what the device gets).
void AudioOut(int16_t *buf, int frames_n)
{
    static Recording mixed(pc_env("WAV")), out(pc_env("WAV_OUT"));
    mixed.Write(buf, frames_n);
    const int vol = host_settings.mute || (host_settings.mute_background && !window_in_front) ? 0 : host_settings.volume.load();
    if (vol != 100)
        for (int k = 0; k < frames_n * 2; k++)
            buf[k] = (int16_t)((int32_t)buf[k] * vol / 100);
    out.Write(buf, frames_n);
}

void SDLCALL AudioCb(void *, SDL_AudioStream *s, int need, int)
{
    static const bool log = pc_env("AUDIO_LOG") != nullptr;
    if (log) {   // the callback's size and spacing, once a second (PC_AUDIO_LOG)
        static uint64_t t0, last; static int n, maxneed; static double maxgap;
        const uint64_t now = host_ticks_ns();
        if (last) maxgap = std::max(maxgap, (now - last) / 1e6);
        last = now; n++; maxneed = std::max(maxneed, need / 4);
        if (!t0) t0 = now;
        if (now - t0 >= 1000000000ull) {
            fprintf(stderr, "[host] audio callbacks %d, largest %d frames, largest gap %.1f ms\n", n, maxneed, maxgap);
            t0 = now; n = 0; maxneed = 0; maxgap = 0;
        }
    }
    int16_t buf[4096];
    while (need > 0) {
        int frames_n = std::min(need / 4, 1024);
        if (frames_n <= 0)
            break;
        g_mix(buf, frames_n, g_mix_user);
        AudioOut(buf, frames_n);
        SDL_PutAudioStreamData(s, buf, frames_n * 4);
        need -= frames_n * 4;
    }
}

// headless: a thread pulls the mix at the real rate and drops it, so audio-paced code (FMV, waveOut) runs
void *NullAudio(void *)
{
    int16_t buf[441 * 2];
    uint64_t next = host_ticks_ns();
    for (;;) {
        g_mix(buf, 441, g_mix_user);
        AudioOut(buf, 441);
        next += 10000000ull;
        uint64_t now = host_ticks_ns();
        if (next > now) host_sleep_ns(next - now);
        else if (now - next > 100000000ull) next = now;
    }
    return nullptr;
}
}   // namespace

void host_audio_start(host_mix_fn fn, void *user)
{
    static bool started;
    g_mix = fn;
    g_mix_user = user;
    if (host_headless() && !started) {
        started = true;
        pthread_t t;
        pthread_create(&t, nullptr, NullAudio, nullptr);
        pthread_detach(t);
        g_audio_period = 441;
    }
    if (host_headless() || g_astream)
        return;
    SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 44100 };
    // a short device period (256 frames, 5.8 ms): the mixer is pulled in small steps, so a game that writes its
    // stream just ahead of the play cursor (30 ms) is never overtaken by one large pull (1024 frames by default: the
    // last lap of its ring was heard again, an echo). The device may give another size.
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "256");
    g_astream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, AudioCb, nullptr);
    if (!g_astream) {
        fprintf(stderr, "[host] no audio: %s\n", SDL_GetError());
        return;
    }
    SDL_AudioSpec dev; int frames = 0;
    g_audio_period = 1024;
    if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(g_astream), &dev, &frames)) {
        fprintf(stderr, "[host] audio device %d Hz, %d frames a period\n", dev.freq, frames);
        if (frames > 0 && dev.freq > 0) g_audio_period = (int)((int64_t)frames * 44100 / dev.freq);
    }
    SDL_ResumeAudioStreamDevice(g_astream);
}

int host_audio_period(void) { return g_audio_period.load(); }
