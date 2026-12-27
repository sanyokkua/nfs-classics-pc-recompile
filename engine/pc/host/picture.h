// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The picture, on Metal: the game's newest frame, enlarged to its place in the window, with the effects the player chose and the FPS
// meter. picture.mm knows no window: it draws into the texture it is given, so a test can look at the result. Main thread.
#pragma once
#import <Metal/Metal.h>
#include <cstdint>
#include <string>

struct PictureParams {
    int aspect = 0;             // 0 the picture's shape, 1 stretch, 2 a whole multiple of base_h
    int filter = 1;             // 0 nearest, 1 bilinear, 2 sharp bilinear
    int crt = 0;                // 0 off, 1 scanlines, 2 scanlines and mask
    int fxaa = 0;
    int sharpen = 0, bloom = 0, vignette = 0, chromatic = 0, grain = 0, deband = 0, flare = 0;      // 0 off .. 3 high
    int color = 0;              // 0 original, 1 vivid, 2 warm, 3 cool, 4 cinematic
    int brightness = 0, contrast = 0, saturation = 0, gamma = 0, warmth = 0;                                    // -3..3
    float display_aspect = 4.0f / 3;    // the frame's shape
    int base_h = 0;             // the game's display mode height (whole multiples, scanlines); 0: the frame's
    bool fps = false;           // the FPS meter: its two numbers, corner and size (core/fps_meter.h)
    int fps_rate = 0, fps_slowest = 0, fps_corner = 0, fps_size = 1;
};

// A picture drawn on the GPU by a game-side renderer (rows.mm). The scene runs once per refresh, when the GPU is done with the last one;
// it records its drawing into the command buffer and gives its texture, fresh when it drew a new one. commands is nil when nothing is
// shown (a minimised window): it still takes its frames. A scene drawn elsewhere on picture_queue() leaves the buffer alone. The newest of a scene and an uploaded frame is shown.
struct PictureScene {
    id<MTLTexture> texture;
    bool fresh;
    float shape;                // width / height it is shown at (512x240 shown at 4:3); 0: the texture's own
    int lines;                  // the game's lines, for whole multiples and scanlines; 0: as PictureParams.base_h says
};
typedef bool (*PictureSceneFn)(id<MTLCommandBuffer> commands, PictureScene *out);
void picture_set_scene(PictureSceneFn fn);      // any thread
bool picture_ready();                           // the device is up (any thread)
id<MTLDevice> picture_device();

// Makes the device and every pipeline, for a target of this format.
bool picture_start(MTLPixelFormat target, std::string &error);
id<MTLCommandQueue> picture_queue();
void picture_upload(const uint32_t *px, int w, int h, int pitch);       // a new frame, RGBA; the GPU must be done with the last refresh
void picture_draw(id<MTLCommandBuffer> commands, id<MTLTexture> target, const PictureParams &p);
bool picture_scene_size(int *w, int *h);        // the size of the scene's picture on screen; false when an uploaded frame is shown
void picture_scene_read(int x, int y, int w, int h, uint32_t *out);     // its pixels, RGBA (test runs: waits for the GPU; after picture_scene_size, same thread as picture_draw)
bool picture_rect(float r[4]);                  // where the last picture went: x, y, w, h. false before the first
