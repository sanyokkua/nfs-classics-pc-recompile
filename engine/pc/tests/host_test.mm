// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The host without a window or a game: the settings of earlier versions, the table's rules, the FPS counter's place, and what Metal draws
// (against the CPU drawing of the same rows). Needs a Mac with Metal.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <random>
#include <set>

#include "../game.h"
#include "../glide/glide_metal_test.h"
#include "../host/host_int.h"
#include "../host/picture.h"
#include "../host/rows.h"
#include "../host/rows_test.h"
#include "core/overlay_core.h"

const char game_title[] = "Test Game", game_exe[] = "GAME.EXE", game_folder[] = "GAME";
void game_setup(void) {}
extern "C" {
#include "../x86/x86.h"
}
const struct x86_fn_entry x86_functions[1] = {};      // the lifted code's table: none here
const unsigned x86_function_count = 0;

static int failed;
#define CHECK(x) do { if (!(x)) { failed++; fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

static void test_settings_migration()
{
    CHECK(settings_text_migrated("; note\nsharpen=1\nlens_flare=2\nNFS_CRT=1\nkey.left_stick_x=D\nview2=a=b\n", "NFS") ==
          "; note\nNFS_SHARPEN=1\nNFS_LENS_FLARE=2\nNFS_CRT=1\nkey.left_stick_x=D\nNFS_VIEW2=a=b\n");
    CHECK(settings_text_migrated("", "NFS").empty());
    // One port kept the window's row and the race's shape under one key: told apart by their values
    const auto two = [](const char *x, const char *y) { return settings_text_migrated(std::string("aspect=") + x + "\naspect=" + y + "\n", "P"); };
    CHECK(two("stretch", "16:9") == "P_ASPECT=stretch\nP_RACE_ASPECT=16:9\n");
    CHECK(two("16:10", "4:3") == "P_RACE_ASPECT=16:10\nP_ASPECT=4:3\n");
    CHECK(two("4:3", "16:9") == "P_ASPECT=4:3\nP_RACE_ASPECT=16:9\n");
    CHECK(two("integer", "4:3") == "P_ASPECT=integer\nP_RACE_ASPECT=4:3\n");
    CHECK(two("4:3", "stretch") == "P_RACE_ASPECT=4:3\nP_ASPECT=stretch\n");
    CHECK(two("4:3", "4:3") == "P_ASPECT=4:3\nP_RACE_ASPECT=4:3\n");
    CHECK(settings_text_migrated("aspect=4:3\nrace_aspect=16:9\n", "P") == "P_ASPECT=4:3\nP_RACE_ASPECT=16:9\n");
}

static void test_table()
{
    static const HostControl controls[] = { { HOST_PAD_RT, "Accelerate", "Drives." }, { HOST_PAD_STICKS, "Steer", "Turns." } };
    host_controls(controls, 2);
    input_start();
    settings_build();
    int n = 0;
    const OverlayRow *rows = overlay_game_rows(&n);
    std::set<std::string> keys;
    for (int i = 0; i < n; i++) {
        const OverlayRow &r = rows[i];
        const bool layout = r.section == OV_CONTROLS && !r.key;      // the lists of buttons and keys have no order
        const char *problem = layout ? nullptr : ov::row_order_problem(&r);
        if (problem) fprintf(stderr, "%s: %s\n", r.label, problem);
        CHECK(!problem);
        CHECK(r.def >= 0 && (r.n == 0 || r.def < r.n));
        if (r.key) { CHECK(keys.insert(r.key).second); CHECK(!strncmp(r.key, PC_PREFIX "_", strlen(PC_PREFIX) + 1)); }
    }
    int hidden = 0;                         // the FPS meter's corner and size: there while it is on
    host_settings.fps = 0;
    for (int i = 0; i < n; i++) hidden += rows[i].visible && !rows[i].visible();
    host_settings.fps = 1;
    for (int i = 0; i < n; i++) hidden -= rows[i].visible && !rows[i].visible();
    host_settings.fps = 0;
    CHECK(hidden == 2);
    int k = 0;
    const OverlayControl *c = overlay_game_controls(&k);
    CHECK(k == 2 && c[0].console_control == ov::X3_RT && c[1].console_control == ov::X3_LSTICK_X && !c[0].default_key);
}

static std::vector<uint32_t> read_texture(id<MTLTexture> t, size_t bytes)
{
    const NSUInteger w = t.width, h = t.height;
    id<MTLBuffer> b = [picture_device() newBufferWithLength:w * h * bytes options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> c = [picture_queue() commandBuffer];
    id<MTLBlitCommandEncoder> e = [c blitCommandEncoder];
    [e copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1) toBuffer:b destinationOffset:0
        destinationBytesPerRow:w * bytes destinationBytesPerImage:0];
    [e endEncoding];
    [c commit];
    [c waitUntilCompleted];
    CHECK(c.status == MTLCommandBufferStatusCompleted);
    std::vector<uint32_t> out(w * h);
    for (size_t i = 0; i < out.size(); i++) out[i] = bytes == 4 ? ((const uint32_t *)b.contents)[i] : ((const uint8_t *)b.contents)[i];
    return out;
}

static id<MTLTexture> make_target(NSUInteger w, NSUInteger h)
{
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    d.storageMode = MTLStorageModePrivate;
    return [picture_device() newTextureWithDescriptor:d];
}

static std::vector<uint32_t> drawn(const PictureParams &p, NSUInteger w, NSUInteger h)
{
    id<MTLTexture> t = make_target(w, h);
    id<MTLCommandBuffer> c = [picture_queue() commandBuffer];
    picture_draw(c, t, p);
    [c commit];
    [c waitUntilCompleted];
    CHECK(c.status == MTLCommandBufferStatusCompleted);
    return read_texture(t, 4);
}

static id<MTLTexture> g_scene_texture;
static float g_scene_shape;
static int g_scene_lines;
static bool a_scene(id<MTLCommandBuffer>, PictureScene *out) { *out = { g_scene_texture, true, g_scene_shape, g_scene_lines }; return true; }

// a console's picture: 512 x 240 shown at 4:3
// The FPS meter: drawn in its corner and nowhere else, larger with each size (after test_picture: its frame is still there)
static void test_meter()
{
    const NSUInteger w = 640, h = 480;
    const std::vector<uint32_t> bare = drawn({}, w, h);
    size_t smaller = 0, green = 0;
    for (int size = 0; size < 3; size++, smaller = green)
        for (int corner = 0; corner < 4; corner++) {
            PictureParams p;
            p.fps = true; p.fps_rate = 60; p.fps_slowest = 17; p.fps_corner = corner; p.fps_size = size;
            const std::vector<uint32_t> with = drawn(p, w, h);
            size_t astray = 0;
            green = 0;
            for (size_t y = 0; y < h; y++)
                for (size_t x = 0; x < w; x++) {
                    const uint32_t c = with[y * w + x];
                    green += (c & 0xFFFFFF) == 0x4DFF33;
                    astray += c != bare[y * w + x] && ((x >= w / 2) != (corner & 1) || (y >= h / 2) != (corner >> 1));
                }
            CHECK(green > smaller && !astray);
        }
}

static void test_scene_shape()
{
    float at[4] = {};
    PictureParams p;
    const auto is = [&](float x, float y, float w, float h) { return picture_rect(at) && at[0] == x && at[1] == y && at[2] == w && at[3] == h; };
    g_scene_texture = make_target(512, 240);
    picture_set_scene(a_scene);
    p.base_h = 480;
    drawn(p, 800, 300);
    CHECK(is(80, 0, 640, 300));                                 // no shape given: the texture's
    g_scene_shape = 4.0f / 3;
    drawn(p, 800, 300);
    CHECK(is(200, 0, 400, 300));
    p.aspect = 2;
    g_scene_lines = 240;
    drawn(p, 800, 500);
    CHECK(is(80, 10, 640, 480));                                // 2 x 240 lines
    g_scene_texture = make_target(2048, 960);                   // enlarged 4 times: the lines stay the game's
    drawn(p, 800, 500);
    CHECK(is(80, 10, 640, 480));
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:4 height:2 mipmapped:NO];
    d.storageMode = MTLStorageModeShared;
    g_scene_texture = [picture_device() newTextureWithDescriptor:d];
    const uint32_t px[8] = { 1, 2, 3, 4, 0xff030201, 6, 7, 8 };
    [g_scene_texture replaceRegion:MTLRegionMake2D(0, 0, 4, 2) mipmapLevel:0 withBytes:px bytesPerRow:16];
    drawn(p, 800, 500);
    int w = 0, h = 0;
    uint32_t back[8] = {}, one = 0;
    CHECK(picture_scene_size(&w, &h) && w == 4 && h == 2);      // a shot of a picture the GPU drew
    picture_scene_read(0, 0, 4, 2, back);
    picture_scene_read(0, 1, 1, 1, &one);
    CHECK(!memcmp(back, px, sizeof px) && one == 0xff030201);
    picture_upload(px, 4, 2, 4);
    g_scene_texture = nil;
    drawn(p, 800, 500);
    CHECK(!picture_scene_size(&w, &h));                         // an uploaded frame is shown
    picture_set_scene(nullptr);
}

static void test_picture()
{
    const int w = 64, h = 48;
    std::vector<uint32_t> px((size_t)(w * h));
    std::mt19937 r(1);
    for (uint32_t &x : px) x = r() | 0xff000000u;
    PictureParams p;
    p.filter = 0;
    picture_upload(px.data(), w, h, w);
    CHECK(drawn(p, 64, 48) == px);                              // the same size: not one pixel changed
    p.filter = 1;
    CHECK(drawn(p, 64, 48) == px);
    p.filter = 0;
    const std::vector<uint32_t> big = drawn(p, 200, 96);        // 2x, bars of 36 left and right
    size_t wrong = 0;
    for (int y = 0; y < 96; y++)
        for (int x = 0; x < 200; x++) {
            const uint32_t want = x < 36 || x >= 164 ? 0xff000000u : px[(size_t)(y / 2 * w + (x - 36) / 2)];
            wrong += big[(size_t)(y * 200 + x)] != want;
        }
    CHECK(wrong == 0);
    p.aspect = 2;                                               // whole multiples: 130 high holds 2 x 48
    drawn(p, 300, 130);
    float at[4];
    CHECK(picture_rect(at) && at[2] == 128 && at[3] == 96 && at[0] == 86 && at[1] == 17);
    p.aspect = 1;
    drawn(p, 300, 130);
    CHECK(picture_rect(at) && at[2] == 300 && at[3] == 130);
    p.aspect = 0;

    // each effect changes the picture, and only while it is on
    const std::vector<uint32_t> plain = drawn(p, 128, 96);
    int PictureParams::*const each[] = { &PictureParams::crt, &PictureParams::fxaa, &PictureParams::sharpen, &PictureParams::bloom, &PictureParams::vignette,
        &PictureParams::chromatic, &PictureParams::grain, &PictureParams::flare, &PictureParams::color, &PictureParams::brightness,
        &PictureParams::contrast, &PictureParams::saturation, &PictureParams::gamma };
    int i = 0;
    for (auto field : each) {
        p.*field = 1;
        if (drawn(p, 128, 96) == plain) { failed++; fprintf(stderr, "effect %d changes nothing\n", i); }
        p.*field = 0;
        i++;
    }
    CHECK(drawn(p, 128, 96) == plain);

    std::vector<uint32_t> steps((size_t)(w * h));               // debanding acts on small steps only
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) steps[(size_t)(y * w + x)] = 0xff000000u | 0x010101u * (uint32_t)(100 + x / 8);
    picture_upload(steps.data(), w, h, w);
    const std::vector<uint32_t> bands = drawn(p, 512, 384);
    p.deband = 3;
    CHECK(drawn(p, 512, 384) != bands);
    p.deband = 0;

    // upright: the first line is on top, red stays red
    std::vector<uint32_t> top((size_t)(w * h), 0xff000000u);
    for (int x = 0; x < w; x++) top[(size_t)x] = 0xff0000ffu;
    picture_upload(top.data(), w, h, w);
    const std::vector<uint32_t> up = drawn(p, 64, 48);
    CHECK(up[0] == 0xff0000ffu && up[64 * 47] == 0xff000000u);
}

struct Reference { std::vector<uint8_t> indices; std::vector<uint32_t> rgba; };

// Draws one frame both ways; the CPU's picture goes on in `ref` like the GPU's own does.
static bool same_rows(Reference &ref, int w, int h, int k, const std::function<void(RowsFrame *)> &fill, bool spoil = false)
{
    RowsFrame *f = rows_gpu_begin(w, h, k, w / k, h / k);
    CHECK(f);
    fill(f);
    if (ref.indices.size() != (size_t)(w * h)) ref.indices.assign((size_t)(w * h), 0);
    ref.rgba.resize((size_t)(w * h));
    if (spoil) f->shade[7] ^= 1;
    rows_cpu_draw(f, ref.indices.data(), ref.rgba.data());
    if (spoil) f->shade[7] ^= 1;
    rows_gpu_end(f);
    PictureParams p;
    p.filter = 0;
    const std::vector<uint32_t> shown = drawn(p, (NSUInteger)w, (NSUInteger)h);
    const std::vector<uint32_t> indices = read_texture(rows_test_indices(), 1);
    bool same = shown == ref.rgba;
    for (size_t i = 0; i < indices.size(); i++) same = same && indices[i] == ref.indices[i];
    return same;
}

static void tables(RowsFrame *f, uint32_t seed)
{
    std::mt19937 r(seed);
    for (int i = 0; i < 256; i++) { f->pal[i] = r() | 0xff000000u; f->shade[i] = (uint32_t)(i * 5 + 3) & 255; }
    for (int i = 0; i < f->ow * f->oh; i++) f->overlay[i] = r() % 8 ? 0 : r() | 0xff000000u;
}

static void random_rows(RowsFrame *f, int n, uint32_t seed, int y0, int y1)
{
    std::mt19937 r(seed);
    std::vector<uint8_t> tex(64 * 64);
    for (uint8_t &t : tex) t = r() % 4 == 0 ? 255 : r() % 4 == 0 ? 254 : (uint8_t)r();
    const uint32_t at = rows_gpu_bytes(f, tex.data(), (uint32_t)tex.size());
    for (int i = 0; i < n; i++) {
        RowsRow *q = rows_gpu_row(f);
        q->mode = (int)(r() % 7);
        q->y = y0 + (int)(r() % (uint32_t)(y1 - y0));
        q->x = (int)(r() % (uint32_t)f->w);
        q->n = 1 + (int)(r() % (uint32_t)(f->w - q->x));
        q->tex = at; q->stride = 64; q->lim = 64 * 64;
        if (q->mode <= 2) { q->u = (int)(r() % (64 << 16)); q->v = (int)(r() % (64 << 16)); q->du = (int)(r() % 131072) - 65536; q->dv = (int)(r() % 65536) - 32768; }
        else if (q->mode <= 4) q->n = std::min(q->n, 64);
        else q->u = (int)(r() & 255);
    }
}

static SDL_JoystickID plug_in()
{
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    return SDL_AttachVirtualJoystick(&d);
}

static void pump()
{
    SDL_UpdateJoysticks();
    for (SDL_Event e; SDL_PollEvent(&e);) input_event(e);
    input_poll(0);
}

// Two ports: each controller keeps its own, and only a game that asks gets the second
static void test_two_pads()
{
    const auto joy = [](int i) { HostJoy j; host_joystick(i, &j); return j; };
    CHECK(SDL_Init(SDL_INIT_GAMEPAD | SDL_INIT_EVENTS));
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    const SDL_JoystickID a = plug_in(), b = plug_in();
    CHECK(a && b);
    pump();
    CHECK(joy(0).present && !joy(1).present);
    host_pad_ports(2);
    input_open_first_pad();
    CHECK(joy(0).present && joy(1).present);
    SDL_Joystick *second = SDL_GetJoystickFromID(b);
    CHECK(second && SDL_SetJoystickVirtualButton(second, SDL_GAMEPAD_BUTTON_NORTH, true));
    pump();
    CHECK(joy(0).buttons == 0 && joy(1).buttons == 1u << HOST_PAD_Y);
    CHECK(SDL_DetachVirtualJoystick(a));                        // the first goes: the second stays the second
    pump();
    CHECK(joy(0).present && joy(0).buttons == 0 && joy(0).lx == 32768 && joy(1).buttons == 1u << HOST_PAD_Y);
    const SDL_JoystickID c = plug_in();                         // a new one takes the free port
    pump();
    SDL_Joystick *first = SDL_GetJoystickFromID(c);
    CHECK(first && SDL_SetJoystickVirtualButton(first, SDL_GAMEPAD_BUTTON_SOUTH, true));
    pump();
    CHECK(joy(0).buttons == 1u << HOST_PAD_A && joy(1).buttons == 1u << HOST_PAD_Y);
    CHECK(SDL_SetJoystickVirtualAxis(first, SDL_GAMEPAD_AXIS_LEFTX, 32767 / 10));       // a tenth of the way: below the 12 %
    pump();
    CHECK(joy(0).lx == 32768);
    host_settings.stick_dead = 5;
    pump();
    CHECK(joy(0).lx > 32768 + 1000 && joy(0).lx < 32768 + 3000);
    host_settings.stick_dead = 0;
    CHECK(SDL_SetJoystickVirtualAxis(first, SDL_GAMEPAD_AXIS_LEFTX, 0));                // off: still the exact centre at rest
    pump();
    CHECK(joy(0).lx == 32768 && joy(0).ly == 32768);
    host_settings.stick_dead = 12;
    SDL_DetachVirtualJoystick(b);
    SDL_DetachVirtualJoystick(c);
    pump();
    host_pad_ports(1);
}

static void test_rows()
{
    CHECK(rows_gpu_start());
    Reference ref;
    CHECK(same_rows(ref, 320, 200, 2, [](RowsFrame *f) { tables(f, 1); random_rows(f, 4000, 2, 0, 200); }));       // many rows over each other
    CHECK(same_rows(ref, 320, 200, 2, [](RowsFrame *f) { tables(f, 1); random_rows(f, 300, 3, 50, 90); }));        // a part: the rest stays
    CHECK(same_rows(ref, 320, 200, 2, [](RowsFrame *f) { tables(f, 9); }));                                         // only the palette
    CHECK(same_rows(ref, 320, 200, 2, [](RowsFrame *f) {                                                            // shade, then shade again
        tables(f, 1);
        for (int i = 0; i < 6; i++) { RowsRow *q = rows_gpu_row(f); q->mode = i ? ROWS_SHADE : ROWS_FILL; q->y = 10; q->x = 5 * i; q->n = 100; q->u = 7; }
    }));
    ref = {};
    CHECK(same_rows(ref, 640, 480, 1, [](RowsFrame *f) { tables(f, 4); random_rows(f, 6000, 5, 0, 480); }));       // another size: starts empty
    CHECK(!same_rows(ref, 640, 480, 1, [](RowsFrame *f) {                                                           // the test sees a wrong table
        tables(f, 4);
        for (int m : { (int)ROWS_FILL, (int)ROWS_SHADE }) { RowsRow *q = rows_gpu_row(f); q->mode = m; q->y = 1; q->n = 50; q->u = 7; }
    }, true));
}

// ---- Glide: the GPU against glide_raster.c
struct GlideFrame {
    std::vector<GOp> ops;
    std::vector<GState> states;
    std::vector<uint32_t> pixels;       // of the linear frame buffer write
    GFrame f = {};
};
struct GlideTexture { std::vector<uint32_t> px[9]; GTex t = {}; };

static void noise_texture(GlideTexture &g, int size, uint32_t seed, uint32_t fmt)
{
    std::mt19937 rng(seed);
    g.t.fmt = fmt, g.t.scale = (float)size / 256;
    for (int s = size; s; s /= 2) {
        const int k = g.t.nlev++;
        g.px[k].resize((size_t)(s * s));
        for (int i = 0; i < s * s; i++) g.px[k][(size_t)i] = rng() % 4 ? (uint32_t)rng() : 0xff0000ffu;
        if (fmt == 11) for (uint32_t &c : g.px[k]) c = (c & 0xffffffu) | (c >> 31 ? 0xff000000u : 0);
        g.t.w[k] = g.t.h[k] = s, g.t.lev[k] = g.px[k].data();
    }
}

static GState glide_state(int w, int h)
{
    GState s = {};
    s.cc_fn = 1, s.ac_fn = 1, s.tc_fn = 1, s.tc_afn = 1, s.bl_s = 4, s.bl_as = 4, s.at_fn = 7, s.rgb_mask = 1, s.a_mask = 1, s.depth_mask = 1, s.depth_fn = 1;
    s.clip[2] = w, s.clip[3] = h;
    return s;
}

static void glide_clear(GlideFrame &g, const GState &s, uint32_t colour, float depth, int x0, int y0, int x1, int y1)
{
    GOp o = {};
    o.kind = OP_CLEAR, o.state = (uint32_t)g.states.size(), o.color = colour, o.depth = depth;
    o.bb[0] = x0, o.bb[1] = y0, o.bb[2] = x1, o.bb[3] = y1;
    g.states.push_back(s);
    g.ops.push_back(o);
}

static void glide_triangles(GlideFrame &g, const GState &s, int n, std::mt19937 &rng)
{
    const auto real = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    const float w = (float)g.f.w, h = (float)g.f.h;
    for (int i = 0; i < n; i++) {
        GOp o = {};
        o.kind = OP_TRI, o.state = (uint32_t)g.states.size();
        const float cx = real(0, w), cy = real(0, h);
        float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
        for (GVtx &v : o.v) {
            v.x = std::floor((cx + real(-90, 90)) * 16) / 16, v.y = std::floor((cy + real(-90, 90)) * 16) / 16;
            const float z = real(1, 400);
            v.oow = 1 / z, v.ooz = 65535 / z, v.sow = real(-300, 600) / z, v.tow = real(-300, 600) / z;
            v.r = real(0, 255), v.g = real(0, 255), v.b = real(0, 255), v.a = real(0, 255);
            lo[0] = std::min(lo[0], v.x), lo[1] = std::min(lo[1], v.y), hi[0] = std::max(hi[0], v.x), hi[1] = std::max(hi[1], v.y);
        }
        o.bb[0] = std::max(s.clip[0], (int)std::floor(lo[0])), o.bb[1] = std::max(s.clip[1], (int)std::floor(lo[1]));
        o.bb[2] = std::min(s.clip[2], (int)std::ceil(hi[0]) + 1), o.bb[3] = std::min(s.clip[3], (int)std::ceil(hi[1]) + 1);
        g.ops.push_back(o);
    }
    g.states.push_back(s);
}

static std::vector<uint32_t> glide_gpu_picture(GlideFrame &g)
{
    g.f.l.ops = g.ops.data(), g.f.l.nops = (unsigned)g.ops.size();
    g.f.l.states = g.states.data(), g.f.l.nstates = (unsigned)g.states.size();
    id<MTLCommandBuffer> c = [picture_queue() commandBuffer];
    glide_metal_draw(c, &g.f);
    [c commit];
    [c waitUntilCompleted];
    CHECK(c.status == MTLCommandBufferStatusCompleted);
    return read_texture(glide_metal_framebuffer(), 4);
}

// the share of the framebuffer's pixels that differ from the CPU's by more than 2 in a channel, in percent
static double glide_difference(GlideFrame &g, std::vector<uint32_t> &colour, std::vector<float> &depth, bool spoil = false)
{
    g.f.l.ops = g.ops.data(), g.f.l.nops = (unsigned)g.ops.size();
    g.f.l.states = g.states.data(), g.f.l.nstates = (unsigned)g.states.size();
    for (GState &s : g.states) s.fog_table = g.f.fog[0];
    GTarget t = { g.f.w, g.f.h, g.f.sx, g.f.sy, g.f.ox, colour.data(), depth.data() };
    glide_raster(&g.f.l, &t);
    if (spoil) g.states.back().cc_inv ^= 1;
    const std::vector<uint32_t> gpu = glide_gpu_picture(g);
    size_t n = 0;
    for (size_t i = 0; i < gpu.size(); i++) {
        int d = 0;
        for (int s = 0; s < 32; s += 8) d = std::max(d, std::abs((int)(gpu[i] >> s & 255) - (int)(colour[i] >> s & 255)));
        n += d > 2;
    }
    return 100.0 * (double)n / (double)gpu.size();
}

// The pipelines of a game's own settings against the general function: the same bytes, for any setting
struct GlideSettingsTest {
    static constexpr int W = 320, H = 240, N = 150;
    GlideTexture plain, cut;
    std::vector<GState> states;
    std::vector<GlideSetting> list;
    GlideFrame g;

    GlideSettingsTest()
    {
        noise_texture(plain, 64, 3, 10);
        noise_texture(cut, 64, 4, 11);
        std::mt19937 rng(11);
        const auto one_of = [&](std::initializer_list<int> v) { return (uint8_t)*(v.begin() + rng() % v.size()); };
        for (int i = 0; i < N; i++) {
            GState s = glide_state(W, H);
            if (rng() % 5) s.tex = rng() % 2 ? &plain.t : &cut.t;
            for (uint8_t *fn : { &s.cc_fn, &s.ac_fn, &s.tc_fn, &s.tc_afn }) *fn = one_of({ 1, 1, 3, 3, 3, 3, 4, 4, 5, 6, 7, 8, 9, 16, 31 });
            for (uint8_t *fac : { &s.cc_fac, &s.ac_fac, &s.tc_fac, &s.tc_afac }) *fac = one_of({ 1, 1, 2, 3, 4, 8, 8, 8, 9, 10, 11, 12 });
            s.cc_loc = one_of({ 0, 0, 1 }), s.cc_oth = one_of({ 0, 1, 1, 1, 2 }), s.ac_loc = one_of({ 0, 0, 1, 2 }), s.ac_oth = one_of({ 0, 1, 1, 1, 2 });
            for (uint8_t *inv : { &s.cc_inv, &s.ac_inv, &s.tc_inv, &s.tc_ainv }) *inv = one_of({ 0, 0, 0, 1 });
            s.bl_s = one_of({ 1, 1, 4, 2 }), s.bl_d = one_of({ 5, 5, 0, 4 });
            s.at_fn = one_of({ 7, 7, 4, 4, 6, 1, 5 }), s.at_ref = one_of({ 0, 0, 8, 60, 160 });
            s.chroma = rng() % 4 == 0, s.chroma_rgb = 0xff;
            s.depth_mode = one_of({ 0, 1, 2, 2, 3, 4 }), s.depth_fn = one_of({ 1, 1, 3, 3, 7 }), s.depth_bias = (int16_t)((int)(rng() % 3) * -20);
            s.fog_mode = one_of({ 0, 1, 2, 2 }), s.fog_rgb[0] = 0.5f, s.fog_rgb[2] = 1;
            for (uint8_t *f : { &s.filt_min, &s.filt_mag, &s.mip_mode, &s.clamp_s, &s.clamp_t, &s.a_mask }) *f = rng() % 2;
            for (float &k : s.konst) k = (float)(rng() % 256) / 255;
            s.cull = one_of({ 0, 0, 1, 2 });
            states.push_back(s);
        }
        states.push_back(after(states[0]));
        for (const GState &s : states) list.push_back(entry(s));
    }
    GlideSetting entry(GState s)
    {
        if (s.tex && !s.tex->gpu) { s.tex->gpu = &g; const GlideSetting e = glide_metal_setting(s, &g.f); s.tex->gpu = nullptr; return e; }      // as when it is uploaded
        return glide_metal_setting(s, &g.f);
    }
    // the same triangles once more where the depth is equal: shows what the first pass left in the depth buffer
    static GState after(GState s)
    {
        GState a = glide_state(W, H);
        a.depth_mode = s.depth_mode ? s.depth_mode : 2, a.depth_bias = s.depth_bias, a.depth_fn = 2, a.bl_s = a.bl_d = 4;
        return a;
    }
    std::vector<uint32_t> picture(const GState &s, uint32_t seed)
    {
        std::mt19937 rng(seed);
        g.ops.clear(), g.states.clear();
        g.f.w = W, g.f.h = H, g.f.sx = g.f.sy = 1, g.f.gamma = 1;
        for (int i = 0; i < 64; i++) g.f.fog[0][i] = (float)i / 63, g.f.fog[1][i] = 1 - (float)i / 63;
        glide_clear(g, glide_state(W, H), 0xff402010, 65535, 0, 0, W, H);
        const size_t first = g.ops.size();
        glide_triangles(g, s, 60, rng);
        g.states.back().fog_table = seed % 5 == 4 ? nullptr : g.f.fog[seed % 2];         // the second table and none too
        const std::vector<GOp> again(g.ops.begin() + (ptrdiff_t)first, g.ops.end());
        for (GOp o : again) o.state = (uint32_t)g.states.size(), g.ops.push_back(o);
        g.states.push_back(after(s));
        return glide_gpu_picture(g);
    }
    void run()
    {
        size_t pictures = 0, differ = 0, empty = 0;
        glide_metal_general_draws();
        for (int msaa : { 1, 2, 4 })
            for (const auto &[smooth, aniso] : { std::pair{ 0, 1 }, { 0, 8 }, { 1, 1 }, { 1, 16 } }) {
                glide_opt_msaa = msaa, glide_opt_smooth = smooth, glide_opt_aniso = aniso;
                for (size_t i = 0; i < N; i++) {
                    glide_metal_general(true);
                    const std::vector<uint32_t> general = picture(states[i], (uint32_t)i);
                    CHECK(glide_metal_general_draws() > 0);
                    glide_metal_general(false);
                    const std::vector<uint32_t> own = picture(states[i], (uint32_t)i);
                    const unsigned left = glide_metal_general_draws();
                    pictures++, empty += std::all_of(own.begin(), own.end(), [&](uint32_t p) { return p == own[0]; });
                    if (own != general) {
                        size_t n = 0;
                        int most = 0;
                        for (size_t p = 0; p < own.size(); p++)
                            for (int c = 0; c < 32; c += 8) {
                                const int d = std::abs((int)(own[p] >> c & 255) - (int)(general[p] >> c & 255));
                                n += d != 0, most = std::max(most, d);
                            }
                        differ++, fprintf(stderr, "glide: setting %zu (%016llx), MSAA %dx: %zu values are not the general function's, by up to %d\n", i, (unsigned long long)list[i].setting, msaa, n, most);
                    }
                    // only the second pass may have a setting outside the list
                    CHECK(left == (std::any_of(list.begin(), list.end(), [&](const GlideSetting &e) { const GlideSetting a = entry(after(states[i])); return e.setting == a.setting && e.blend == a.blend; }) ? 0 : 1));
                }
            }
        fprintf(stderr, "glide: %zu pictures with the settings known ahead, %zu differ from the general function's, %zu show nothing\n", pictures, differ, empty);
        CHECK(differ == 0 && empty < pictures / 4);
        // other numbers, the same setting: no entry of its own (that they count: every state above has numbers of its own)
        GState s = states[0];
        s.konst[0] = 1 - s.konst[0], s.konst[1] = 1 - s.konst[1], s.fog_rgb[0] = 0, s.fog_rgb[1] = 1, s.at_ref ^= 255;
        CHECK(entry(s).setting == list[0].setting);
        glide_opt_smooth = 0, glide_opt_msaa = glide_opt_aniso = 1;
        glide_gpu_tex_free(plain.t.gpu), glide_gpu_tex_free(cut.t.gpu);
    }
};

static void test_glide()
{
    static GlideSettingsTest known;
    glide_settings = known.list.data(), glide_settings_count = (int)known.list.size();
    CHECK(glide_gpu_start());
    known.run();
    const int w = 640, h = 480;
    GlideTexture plain, cut;
    noise_texture(plain, 64, 1, 10);
    noise_texture(cut, 128, 2, 11);
    static GlideFrame g;
    const auto begin = [&](uint32_t colour) {
        g.ops.clear(), g.states.clear();
        g.f.w = w, g.f.h = h, g.f.sx = g.f.sy = 1, g.f.gamma = 1;
        for (int i = 0; i < 64; i++) g.f.fog[0][i] = (float)i / 63;
        glide_clear(g, glide_state(w, h), colour, 65535, 0, 0, w, h);
    };
    std::vector<uint32_t> colour((size_t)(w * h));
    std::vector<float> depth((size_t)(w * h));
    struct Case { const char *name; std::function<void(GState &)> set; };
    const auto textured = [&](GState &s, GlideTexture &t) { s.tex = &t.t, s.cc_fn = 3, s.cc_fac = 1, s.cc_oth = 1, s.ac_fn = 3, s.ac_fac = 1, s.ac_oth = 1; };
    const Case cases[] = {
        { "colours", [](GState &) {} },
        { "cull", [](GState &s) { s.cull = 1; } },
        { "texture, nearest", [&](GState &s) { textured(s, plain); } },
        { "texture, bilinear and levels", [&](GState &s) { textured(s, plain); s.filt_min = s.filt_mag = s.mip_mode = 1; } },
        { "clamp", [&](GState &s) { textured(s, plain); s.clamp_s = s.clamp_t = 1; } },
        { "chroma key", [&](GState &s) { textured(s, plain); s.chroma = 1, s.chroma_rgb = 0xff; } },
        { "alpha test", [&](GState &s) { textured(s, cut); s.at_fn = 4, s.at_ref = 8; } },
        { "alpha blending", [](GState &s) { s.bl_s = 1, s.bl_d = 5; } },
        { "additive", [](GState &s) { s.bl_s = 1, s.bl_d = 4; } },
        { "multiply", [](GState &s) { s.bl_s = 2, s.bl_d = 0; } },
        { "w buffer", [](GState &s) { s.depth_mode = 2; } },
        { "z buffer with bias", [](GState &s) { s.depth_mode = 1, s.depth_bias = -20, s.depth_fn = 4; } },
        { "depth only", [](GState &s) { s.depth_mode = 2, s.rgb_mask = s.a_mask = 0; } },
        { "colour mask", [](GState &s) { s.a_mask = 0; } },
        { "fog by w", [](GState &s) { s.fog_mode = 2, s.fog_rgb[0] = 0.5f, s.fog_rgb[2] = 1; } },
        { "constant colour", [](GState &s) { s.cc_fn = 7, s.cc_fac = 3, s.cc_loc = 1, s.konst[0] = 0.25f, s.konst[1] = 0.5f, s.konst[3] = 0.75f; } },
        { "clip window", [](GState &s) { s.clip[0] = 100, s.clip[1] = 50, s.clip[2] = 400, s.clip[3] = 300; } },
    };
    std::mt19937 rng(7);
    for (const Case &c : cases) {
        begin(0xff402010);
        GState s = glide_state(w, h);
        c.set(s);
        glide_triangles(g, s, 60, rng);
        const double off = glide_difference(g, colour, depth);
        fprintf(stderr, "glide: %-30s %.3f %% of the pixels differ\n", c.name, off);
        CHECK(off < 0.2);
    }
    // the framebuffer stays between frames; a clear and game pixels in a part of it
    g.ops.clear(), g.states.clear();
    glide_clear(g, glide_state(w, h), 0x80123456, 65535, 10, 20, 200, 100);
    GOp o = {};
    o.kind = OP_LFB, o.state = 0, o.lx = 300, o.ly = 200, o.lw = 64, o.lh = 32;
    o.bb[0] = 300, o.bb[1] = 200, o.bb[2] = 364, o.bb[3] = 232;
    g.pixels.resize(64 * 32);
    for (uint32_t &p : g.pixels) p = rng() % 3 ? rng() | 0xff000000u : 0;
    o.lfb = g.pixels.data();
    g.ops.push_back(o);
    CHECK(glide_difference(g, colour, depth) < 0.2);
    // the test sees a wrong picture
    begin(0);
    glide_triangles(g, glide_state(w, h), 60, rng);
    CHECK(glide_difference(g, colour, depth, true) > 5);
    // MSAA changes edges only
    glide_opt_msaa = 4;
    begin(0);
    glide_triangles(g, glide_state(w, h), 20, rng);
    const double edges = glide_difference(g, colour, depth);
    fprintf(stderr, "glide: MSAA 4x changes %.2f %%\n", edges);
    CHECK(edges > 0.1 && edges < 12);
    glide_opt_msaa = 1;
    // smooth cut-out edges: a magnified texture with holes has the same outline drawn opaque and nearly transparent (menu text over a dimmed race)
    const auto cut_out = [&](float alpha, int smooth, int msaa, int ref = 8) {
        glide_opt_smooth = smooth, glide_opt_msaa = msaa;
        begin(0xff402010);
        GState s = glide_state(w, h);
        textured(s, cut);
        s.ac_loc = 1, s.konst[3] = alpha, s.at_fn = 4, s.at_ref = (uint8_t)ref, s.filt_min = s.filt_mag = 1, s.a_mask = 0;
        static const float corner[4][2] = { { 100, 40 }, { 540, 40 }, { 540, 440 }, { 100, 440 } };
        for (int half = 0; half < 2; half++) {
            GOp q = {};
            q.kind = OP_TRI, q.state = (uint32_t)g.states.size();
            q.bb[0] = 100, q.bb[1] = 40, q.bb[2] = 541, q.bb[3] = 441;
            for (int k = 0; k < 3; k++) {
                const int n = k ? half + k : 0;     // 0 1 2, then 0 2 3
                GVtx &v = q.v[k];
                v.x = corner[n][0], v.y = corner[n][1], v.oow = 1, v.r = v.g = v.b = v.a = 255;
                v.sow = v.x > 300 ? 256 : 0, v.tow = v.y > 200 ? 256 : 0;
            }
            g.ops.push_back(q);
        }
        g.states.push_back(s);
        glide_difference(g, colour, depth);
        return read_texture(glide_metal_framebuffer(), 4);
    };
    const auto share = [](const std::vector<uint32_t> &a, const std::vector<uint32_t> &b) {
        size_t n = 0;
        for (size_t i = 0; i < a.size(); i++) n += ((a[i] ^ b[i]) & 0xffffffu) != 0;
        return a.size() == b.size() ? 100.0 * (double)n / (double)a.size() : 100.0;
    };
    const std::vector<uint32_t> stepped = cut_out(1, 0, 1);
    for (int msaa : { 1, 2, 4 }) {
        const std::vector<uint32_t> opaque = cut_out(1, 1, msaa);
        fprintf(stderr, "glide: smooth cut-out, MSAA %dx: %.2f %% of the pixels change\n", msaa, share(stepped, opaque));
        CHECK(share(stepped, opaque) > 1);
        for (float alpha : { 0.6f, 0.4f, 0.1f }) {
            const double off = share(opaque, cut_out(alpha, 1, msaa));
            fprintf(stderr, "glide: ... at alpha %.1f: %.2f %% differ from the opaque outline\n", alpha, off);
            CHECK(off < 0.01);
        }
    }
    CHECK(share(cut_out(1, 1, 1), cut_out(1, 1, 1, 160)) == 0);         // the outline does not depend on the reference (leaves tested against 160)
    // too transparent for the test: nothing is drawn, smooth or not
    const std::vector<uint32_t> none = cut_out(0.02f, 1, 1);
    CHECK(share(cut_out(0.02f, 0, 1), none) == 0 && share(none, cut_out(0, 1, 1)) == 0);
    glide_opt_smooth = 0, glide_opt_msaa = 1;
    CHECK(glide_metal_late_pipelines() == 0);
    glide_gpu_tex_free(plain.t.gpu);
    glide_gpu_tex_free(cut.t.gpu);
    picture_set_scene(nullptr);
}

int main()
{
    @autoreleasepool {
        setenv(PC_VAR("HEADLESS"), "1", 1);
        test_settings_migration();
        test_table();
        test_two_pads();
        std::string error;
        if (!picture_start(MTLPixelFormatRGBA8Unorm, error)) { fprintf(stderr, "Metal: %s\n", error.c_str()); return 1; }
        test_picture();
        test_meter();
        test_scene_shape();
        test_rows();
        test_glide();
    }
    printf(failed ? "host_test: %d FAILED\n" : "host_test: ok\n", failed);
    return failed != 0;
}
