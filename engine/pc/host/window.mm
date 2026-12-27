// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The host's main loop: an SDL3 window on the main thread (events, the settings overlay, the picture on Metal), the game on its own thread.
//
// Test variables (PC_ stands for the port's prefix; a row's own variable wins over settings.ini for that run):
// Seconds leave out the time in which the process was stopped (2 s or more).
//   PC_HEADLESS=1       no window, no GPU: frames counted, shots written from the last frame
//   PC_SECONDS=n        quit after n seconds (F<n>: after n presented frames)
//   PC_SHOT=file.ppm    with PC_SHOT_AT=s1,s2,...: the game's last frame (at its own size) at those times; with several times a "%d" in the
//                       name is the shot's number; F<n> instead of a time: when the game has presented n frames; R<t>:
//                       at t race seconds (host_test_race_time; the race waits for the shot, so two runs show the same moment)
//                       PC_SHOT_RANGE=a-b: every frame from the a-th to the b-th presented, as it is presented
//   PC_KEYS="t:vk:down;..."   scripted keys: at t seconds press (1) or release (0) Win32 virtual key vk; F<n> instead of t: when the game has
//                       presented n frames; R<t>: race seconds (host_test_race_time). t:m:x:y:button:down moves the mouse to the game's
//                       pixel x, y; button -1: move only, 0 left, 1 right
//   PC_PAD="t:name:value;..." a virtual pad (input.cpp)
//   PC_WAV=file.wav     every sample the mixer gives, before the volume
//   PC_WAV_OUT=file.wav every sample the sound device gets, after Master Volume and Mute
//   PC_OVERLAY_SCRIPT, PC_OVERLAY_SHOT    the overlay's test script and shots of the window (overlay_core.cpp)
//   PC_TEST_SET="frame:key=value,...;+ms:key=value;@s:key=value;..."   changes rows (key without the prefix) at those game frames, ms after
//                       the entry before, or s seconds after the start, as the menu does; action=<label> runs an action row
//   PC_FPS_LOG=1, PC_INPUT_LOG=1, PC_KEYS_LOG=1, PC_WINDOW_SIZE=WxH (points), PC_LOG_STDERR=1 (never into game.log)
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#include <SDL3/SDL_metal.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#include "core/fps_meter.h"
#include "core/overlay_core.h"
#include "host_int.h"
#include "overlay.h"
#include "picture.h"

namespace
{
// The game thread hands frames over under g_lock; the main thread takes the newest one (swap) and shows it.
struct Frame { std::vector<uint32_t> px; int w = 0, h = 0; float aspect = 4.0f / 3; };
std::mutex g_lock;
Frame g_latest;
bool g_fresh;
Frame g_front;                              // main thread: the frame on screen
std::atomic<int> g_mode_w{ 640 }, g_mode_h{ 480 };
std::atomic<unsigned long long> g_frames{ 0 };
std::mutex g_meter_lock;                // the system tells when a picture was shown, on a thread of its own
FpsMeter g_meter;

SDL_Window *g_window;
CAMetalLayer *g_layer;
id<MTLCommandBuffer> g_last;
int g_headless;
std::atomic<int> g_quitting{ 0 }, g_quit_code{ 0 };

// The newest frame at its own size, as a PPM.
void write_shot(const char *path, const Frame *scene = nullptr)
{
    std::lock_guard<std::mutex> l(g_lock);
    const Frame &f = scene ? *scene : g_fresh || g_front.px.empty() ? g_latest : g_front;
    FILE *out = fopen(path, "wb");
    if (!out) return;
    if (!f.px.empty()) {
        fprintf(out, "P6\n%d %d\n255\n", f.w, f.h);
        std::vector<uint8_t> rgb(f.px.size() * 3);
        for (size_t i = 0; i < f.px.size(); i++) memcpy(&rgb[i * 3], &f.px[i], 3);
        fwrite(rgb.data(), 1, rgb.size(), out);
    }
    fclose(out);
}

// PC_SHOT_AT: what is due by now
struct Shots {
    struct At { double t; long long frame; bool race; };
    const char *name = pc_env("SHOT");
    std::vector<At> at;
    size_t done = 0;
    Shots()
    {
        for (const char *p = pc_env("SHOT_AT") ? pc_env("SHOT_AT") : "10"; p && *p;) {
            at.push_back(*p == 'F' ? At{ 0, atoll(p + 1), false } : *p == 'R' ? At{ atof(p + 1), -1, true } : At{ atof(p), -1, false });
            p = strchr(p, ',');
            if (p) p++;
        }
    }
    void write(int n) const
    {
        char path[1300];
        snprintf(path, sizeof path, name, n);
        Frame scene;                            // a picture the GPU drew never comes by as a frame
        const bool gpu = picture_scene_size(&scene.w, &scene.h);
        if (gpu) {
            scene.px.resize((size_t)scene.w * (size_t)scene.h);
            picture_scene_read(0, 0, scene.w, scene.h, scene.px.data());
        }
        write_shot(path, gpu ? &scene : nullptr);
    }
    void due(double now)
    {
        if (!name || done >= at.size()) return;
        const At &a = at[done];
        if (a.race ? g_race >= a.t : a.frame >= 0 ? (long long)g_frames.load() >= a.frame : now >= a.t) write((int)done++);
        g_shot_race = done < at.size() && at[done].race ? at[done].t : 1e30;
    }
    static std::atomic<double> g_race, g_shot_race;     // the race's seconds; those of the next shot, if it waits for them
};
std::atomic<double> Shots::g_race{ -1 }, Shots::g_shot_race{ 1e30 };

struct GameStart { int (*fn)(void *); void *arg; };
void *game_thread(void *p)
{
    const GameStart *g = (const GameStart *)p;
    host_quit(g->fn(g->arg));
    return nullptr;
}

void start_game(int (*fn)(void *), void *arg)
{
    static GameStart g;
    g = { fn, arg };
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 8u << 20);
    pthread_attr_set_qos_class_np(&a, QOS_CLASS_USER_INTERACTIVE, 0);   // the class of the raster workers: at a lower one they take its cores
    pthread_create(&t, &a, game_thread, &g);
    pthread_detach(t);
}

bool open_window()
{
    int w = 1280, h = 960;
    if (const char *s = pc_env("WINDOW_SIZE"))
        if (sscanf(s, "%dx%d", &w, &h) != 2 || w < 320 || h < 240) w = 1280, h = 960;
    SDL_WindowFlags flags = SDL_WINDOW_METAL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (settings_value(PC_VAR("FULLSCREEN"))) flags |= SDL_WINDOW_FULLSCREEN;
    g_window = SDL_CreateWindow(player_title.c_str(), w, h, flags);
    SDL_MetalView view = g_window ? SDL_Metal_CreateView(g_window) : nullptr;
    std::string error = SDL_GetError();
    if (!view || !picture_start(MTLPixelFormatBGRA8Unorm, error)) {
        fprintf(stderr, "[host] no picture: %s\n", error.c_str());
        if (!pc_env("SECONDS")) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, player_title.c_str(), ("The picture did not start: " + error).c_str(), g_window);
        return false;
    }
    g_layer = (__bridge CAMetalLayer *)SDL_Metal_GetLayer(view);
    g_layer.device = picture_device();
    g_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    g_layer.framebufferOnly = NO;           // the overlay's shots read it
    CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    g_layer.colorspace = srgb;
    CGColorSpaceRelease(srgb);
    input_window(g_window);
    return true;
}

// Shows the newest frame. One refresh is on the GPU at a time: the shortest way from the game to the screen, and its buffers are free again.
void show()
{
    [g_last waitUntilCompleted];
    g_last = nil;
    const HostSettings &s = host_settings;
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(g_window, &w, &h);
    id<CAMetalDrawable> drawable = nil;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(g_window);
    window_in_front = (flags & SDL_WINDOW_INPUT_FOCUS) != 0;
    if (!(flags & SDL_WINDOW_MINIMIZED) && w > 0 && h > 0) {
        if (g_layer.displaySyncEnabled != (s.vsync != 0)) g_layer.displaySyncEnabled = s.vsync != 0;
        const CGSize size = CGSizeMake(w, h);
        if (!CGSizeEqualToSize(g_layer.drawableSize, size)) g_layer.drawableSize = size;
        drawable = [g_layer nextDrawable];
    } else SDL_Delay(10);

    const uint64_t made = g_frames;         // read before the frame is taken: a newer one counts at the next refresh
    bool fresh = false;
    {
        std::lock_guard<std::mutex> l(g_lock);
        std::swap(fresh, g_fresh);
        if (fresh) std::swap(g_front, g_latest);
    }
    if (fresh) picture_upload(g_front.px.data(), g_front.w, g_front.h, g_front.w);

    PictureParams p;
    p.aspect = s.aspect; p.filter = s.filter; p.crt = s.crt; p.fxaa = s.fxaa;
    p.sharpen = s.sharpen; p.bloom = s.bloom; p.vignette = s.vignette; p.chromatic = s.chromatic; p.grain = s.grain; p.deband = s.deband; p.flare = s.flare;
    p.color = s.color; p.brightness = s.brightness; p.contrast = s.contrast; p.saturation = s.saturation; p.gamma = s.gamma; p.warmth = s.warmth;
    p.display_aspect = g_front.aspect;
    p.base_h = g_front.h > 0 && g_mode_h > g_front.h ? 0 : g_mode_h.load();     // a frame smaller than the mode is not the game's picture: its own height
    p.fps = s.fps; p.fps_corner = s.fps_corner; p.fps_size = s.fps_size;
    {
        std::lock_guard<std::mutex> l(g_meter_lock);
        g_meter.idle(CACurrentMediaTime());
        p.fps_rate = g_meter.rate; p.fps_slowest = g_meter.slowest_ms;
    }
    if (!drawable) { picture_draw(nil, nil, p); return; }
    id<MTLCommandBuffer> commands = [picture_queue() commandBuffer];
    picture_draw(commands, drawable.texture, p);
    overlay_present_metal((__bridge void *)commands, (__bridge void *)drawable.texture);
    static uint64_t counted;
    if (made != counted) {      // a new picture of the game
        counted = made;
        [drawable addPresentedHandler:^(id<MTLDrawable> d) {
            const double now = d.presentedTime > 0 ? d.presentedTime : CACurrentMediaTime();     // no time: a locked screen
            std::lock_guard<std::mutex> l(g_meter_lock);
            g_meter.shown(now);
        }];
    }
    [commands presentDrawable:drawable];
    [commands commit];
    g_last = commands;
}

// PC_TEST_SET (see the top)
void test_set(double now)
{
    static const char *next = pc_env("TEST_SET");
    static uint64_t last;
    if (!next || !*next) return;
    const char kind = *next, *colon = strchr(next, ':');
    const double at = atof(kind == '+' || kind == '@' ? next + 1 : next);
    if (!colon || (kind == '@' ? now < at : kind == '+' ? (double)(host_ticks_ns() - last) < at * 1e6 : (double)g_frames.load() < at)) return;
    last = host_ticks_ns();
    const char *end = colon + strcspn(colon, ";");
    std::string list(colon + 1, end);
    next = *end ? end + 1 : end;
    for (size_t i = 0; i < list.size();) {
        const size_t stop = std::min(list.find(',', i), list.size());
        const std::string item = list.substr(i, stop - i);
        std::string key = item.substr(0, item.find('='));
        const std::string value = item.substr(std::min(item.size(), key.size() + 1));
        fprintf(stderr, "[host] test: frame %llu %s\n", g_frames.load(), item.c_str());
        if (key == "action") { if (!settings_action(value.c_str())) fprintf(stderr, "[host] test: no such action\n"); }
        else for (char &c : key) c = (char)toupper((unsigned char)c);
        if (key != "action") settings_choose((std::string(PC_PREFIX "_") + key).c_str(), value.c_str());
        i = stop + 1;
    }
}

void toggle_fullscreen() { overlay_host_fullscreen(!(SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN)); }

void events()
{
    static uint64_t moved = host_ticks_ns();
    for (SDL_Event e; SDL_PollEvent(&e);) {
        if (e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) moved = host_ticks_ns();
        if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) { g_quitting = 1; continue; }
        const bool enter = e.type == SDL_EVENT_KEY_DOWN && (e.key.scancode == SDL_SCANCODE_RETURN || e.key.scancode == SDL_SCANCODE_KP_ENTER);
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
            ((e.key.scancode == SDL_SCANCODE_F && (e.key.mod & SDL_KMOD_GUI)) || (enter && (e.key.mod & SDL_KMOD_ALT)))) {
            toggle_fullscreen();
            continue;
        }
        if (overlay_sdl_event(&e) || (enter && (e.key.mod & SDL_KMOD_GUI))) continue;
        input_event(e);
    }
    overlay_main_tick();
    // over the game the mouse pointer shows while it moves, and is gone after 2 s
    const bool want = ov::cursor_shown() || host_ticks_ns() - moved < 2000000000ull;
    if (want != SDL_CursorVisible()) want ? SDL_ShowCursor() : SDL_HideCursor();
}
}   // namespace

// ================================================================ host.h

uint64_t host_ticks_ns(void) { return clock_gettime_nsec_np(CLOCK_MONOTONIC); }
// The race clock stands at t: a shot due by then is taken before the race goes on.
void window_race_time(double t)
{
    if (Shots::g_shot_race > t) return;
    usleep(200000);                         // the last picture may still be with the drawing thread
    Shots::g_race = t;
    while (Shots::g_shot_race <= t && !g_quitting) usleep(2000);
}

void host_sleep_ns(uint64_t ns)
{
    const struct timespec t = { (time_t)(ns / 1000000000ull), (long)(ns % 1000000000ull) };
    nanosleep(&t, nullptr);
}

int host_headless(void) { return g_headless; }
uint64_t host_frames(void) { return g_frames.load(); }
void host_count_frame(void) { g_frames++; }
std::atomic<bool> window_in_front{true};
bool window_pixel(int x, int y, uint32_t *rgb)
{
    int w = 0, h = 0;
    if (picture_scene_size(&w, &h)) {           // drawn by the GPU
        if (x < 0 || y < 0 || x >= w || y >= h) return false;
        uint32_t c = 0;
        picture_scene_read(x, y, 1, 1, &c);
        *rgb = (c & 255) << 16 | (c & 0xff00) | (c >> 16 & 255);
        return true;
    }
    std::lock_guard<std::mutex> l(g_lock);
    const Frame &f = g_fresh || g_front.px.empty() ? g_latest : g_front;
    if (f.px.empty() || x < 0 || y < 0 || x >= f.w || y >= f.h) return false;
    const uint32_t c = f.px[(size_t)y * (size_t)f.w + (size_t)x];
    *rgb = (c & 255) << 16 | (c & 0xff00) | (c >> 16 & 255);
    return true;
}
bool window_picture_rect(float r[4]) { return picture_rect(r); }
void window_mode(int *w, int *h) { *w = g_mode_w; *h = g_mode_h; }

void host_set_mode(int w, int h, int)
{
    g_mode_w = std::max(w, 1);
    g_mode_h = std::max(h, 1);
}

void host_present_rgba(const uint32_t *px, int w, int h, int pitch, float aspect)
{
    if (!px || w <= 0 || h <= 0) return;
    {
        std::lock_guard<std::mutex> l(g_lock);
        g_latest.px.resize((size_t)w * (size_t)h);
        for (int y = 0; y < h; y++) memcpy(&g_latest.px[(size_t)y * (size_t)w], px + (ptrdiff_t)y * pitch, (size_t)w * 4);
        g_latest.w = w;
        g_latest.h = h;
        g_latest.aspect = aspect > 0 ? aspect : 4.0f / 3;
        g_fresh = true;
    }
    const long long n = (long long)++g_frames;
    struct Range { long long from = -1, to = -2; Range() { if (pc_env("SHOT_RANGE") && pc_env("SHOT")) sscanf(pc_env("SHOT_RANGE"), "%lld-%lld", &from, &to); } };
    static const Range range;
    if (n >= range.from && n <= range.to) {
        char path[1300];
        snprintf(path, sizeof path, pc_env("SHOT"), (int)n);
        write_shot(path);
    }
}

static std::vector<uint32_t> g_converted;           // game thread
void host_present8(const uint8_t *px, int pitch, const uint32_t pal[256])
{
    const int w = g_mode_w, h = g_mode_h;
    g_converted.resize((size_t)w * (size_t)h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) g_converted[(size_t)y * (size_t)w + (size_t)x] = pal[px[y * pitch + x]];
    host_present_rgba(g_converted.data(), w, h, w, 4.0f / 3);
}

void host_present16(const uint16_t *px, int pitch, int r5g6b5)
{
    const int w = g_mode_w, h = g_mode_h;
    g_converted.resize((size_t)w * (size_t)h);
    for (int y = 0; y < h; y++) {
        const uint16_t *row = (const uint16_t *)((const uint8_t *)px + y * pitch);
        for (int x = 0; x < w; x++) {
            const uint32_t v = row[x];
            uint32_t r, g, b = v & 31;
            if (r5g6b5) { r = v >> 11 & 31; g = v >> 5 & 63; g = g << 2 | g >> 4; }
            else { r = v >> 10 & 31; g = v >> 5 & 31; g = g << 3 | g >> 2; }
            g_converted[(size_t)y * (size_t)w + (size_t)x] = (r << 3 | r >> 2) | g << 8 | (b << 3 | b >> 2) << 16 | 0xff000000u;
        }
    }
    host_present_rgba(g_converted.data(), w, h, w, 4.0f / 3);
}

void overlay_host_fullscreen(int on)
{
    fprintf(stderr, "[host] full screen %s\n", on ? "on" : "off");
    SDL_SetWindowFullscreen(g_window, on != 0);
}
void overlay_host_quit(void) { g_quitting = 1; }

void host_quit(int code)
{
    g_quit_code = code;
    g_quitting = 1;
    if (g_headless) exit(code);
}

int host_run(int (*game_main)(void *), void *arg, const char *title)
{
    g_headless = pc_env("HEADLESS") && atoi(pc_env("HEADLESS"));
    if (host_init(title) != 0) {
        fprintf(stderr, "[host] cannot make the player folder\n");
        return 1;
    }
    if (!g_headless) {
        for (const char *v : { PC_VAR("SHOT"), PC_VAR("WAV"), PC_VAR("WAV_OUT"), PC_VAR("OVERLAY_SHOT"), PC_VAR("DUMP_SURFACES") }) player_absolute_env(v);
        player_open_log();
        if (chdir(player_dir.c_str()) != 0) fprintf(stderr, "[host] cannot enter %s\n", player_dir.c_str());
    }
    fprintf(stderr, "[host] %s, player folder %s%s\n", title, player_root.c_str(), g_headless ? " (headless)" : "");
    if (!g_headless) player_migrate_settings();     // a test run never rewrites a player's file
    input_start();
    settings_build();
    ov::core_set_player_dir(player_root);
    overlay_settings_load();

    id activity = nil;
    if (!g_headless) {
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        SDL_SetHint(SDL_HINT_APP_NAME, title);
        // a game, not a background job: no App Nap, no timers put together
        activity = [NSProcessInfo.processInfo beginActivityWithOptions:NSActivityUserInitiated | NSActivityLatencyCritical reason:@"Game"];
    }
    if (!SDL_Init(g_headless ? 0 : SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "[host] SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    if (!g_headless) {
        input_open_first_pad();             // before the game starts: it looks for joysticks once
        if (!open_window()) return 1;
        overlay_init(g_window);
    }
    const char *stop = pc_env("SECONDS");
    const double seconds = stop && *stop != 'F' ? atof(stop) : 0;
    const unsigned long long last_frame = stop && *stop == 'F' ? strtoull(stop + 1, nullptr, 10) : 0;
    const bool fps_log = pc_env("FPS_LOG") != nullptr;
    Shots shots;

    start_game(game_main, arg);
    const uint64_t t0 = host_ticks_ns();
    uint64_t counted = t0;
    unsigned long long counted_frames = 0;
    uint64_t turn = t0, stopped = 0;            // a test run may be stopped for minutes (kill -STOP): its script goes on where it was
    while (!g_quitting) @autoreleasepool {
        const uint64_t at = host_ticks_ns();
        if (at - turn > 2000000000ull) stopped += at - turn;
        turn = at;
        const double now = (double)(at - t0 - stopped) / 1e9;
        input_poll(now);
        if ((seconds > 0 && now >= seconds) || (last_frame && g_frames >= last_frame)) break;
        shots.due(now);
        test_set(now);
        if (g_headless) { host_sleep_ns(5000000); continue; }
        events();
        const uint64_t t = host_ticks_ns();
        if (t - counted >= 500000000ull) {      // twice a second
            const unsigned long long n = g_frames;
            if (fps_log) fprintf(stderr, "[host] %.1f fps\n", (double)(n - counted_frames) * 1e9 / (double)(t - counted));
            counted = t;
            counted_frames = n;
        }
        show();
        if (!host_settings.vsync) SDL_Delay(1);
    }
    if (shots.name && !shots.done) shots.write(0);
    fprintf(stderr, "[host] %llu frames presented\n", g_frames.load());
    fflush(stderr);
    [g_last waitUntilCompleted];
    if (activity) [NSProcessInfo.processInfo endActivity:activity];
    exit(g_quit_code);                          // the game thread may still run: nothing is torn down under it
}
