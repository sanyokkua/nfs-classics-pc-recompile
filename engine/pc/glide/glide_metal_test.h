// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// What the tests use of glide_metal.mm: one frame drawn without a game, and the framebuffer before the gamma.
#pragma once
#import <Metal/Metal.h>
extern "C" {
#include "glide.h"
#include "glide_int.h"
}
void glide_metal_draw(id<MTLCommandBuffer> commands, const GFrame *f);
id<MTLTexture> glide_metal_framebuffer();
GlideSetting glide_metal_setting(const GState &s, const GFrame *f);      // its entry in glide_settings
void glide_metal_general(bool on);              // draw everything with the general function
unsigned glide_metal_general_draws();           // triangle draws it did since the last call
unsigned glide_metal_late_pipelines();          // made while drawing: must stay 0
