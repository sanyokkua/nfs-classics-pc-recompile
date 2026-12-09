/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The Vulkan (MoltenVK) presenter: the latest game frame as a texture; post passes (scaling, bloom, FXAA) into
 * offscreen targets, a last pass (sharpening, bloom, colour, CRT) into the window, then the overlay. Main thread only.
 * From nfs-classics-ps1-recompile (same authors), without its hardware renderer. */
#pragma once
#include <SDL3/SDL.h>
#include <stdint.h>
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>

struct VkrParams {
    int aspect;     /* 0 keep the picture's shape, 1 stretch, 2 integer scale */
    int filter;     /* 0 nearest, 1 bilinear, 2 sharp bilinear */
    int crt;        /* 0 off, 1 scanlines, 2 scanlines + shadow mask */
    int vsync;      /* 0 off, 1 on */
    int sharpen;    /* 0 off, 1 low, 2 medium, 3 high (contrast-adaptive) */
    int bloom;      /* 0 off, 1 low, 2 medium, 3 high */
    int color;      /* 0 original, 1 vivid, 2 warm, 3 cool, 4 cinematic */
    const char *shot;   /* tests: write this frame to this .bmp (NULL: none) */
    float display_aspect;   /* the picture's shape (4/3, 16/9); 0: 4/3 */
    int base_h;     /* the game's display mode height (integer scale and scanlines); 0: the frame's height */
    const char *text;   /* the FPS counter (NULL: none): in a bar beside or under the picture when one is wide enough,
                           else at text_fx, text_fy of the picture's 4:3 middle (0..1: left/top to right/bottom) */
    float text_fx, text_fy;
    int fxaa;       /* post anti-aliasing: 0 off, 1 on */
    int brightness; /* -3..3 */
    int contrast;   /* -3..3 */
    int saturation; /* -3..3 */
    int gamma;      /* -3..3 (0: none) */
    int vignette;   /* 0 off, 1 low, 2 medium, 3 high */
    int chroma;     /* chromatic aberration: 0 off .. 3 high */
    int grain;      /* film grain: 0 off .. 3 high */
    int deband;     /* debanding: 0 off .. 3 high */
    int flare;      /* lens flare: 0 off .. 3 high */
};

/* Loads MoltenVK, makes the instance, device and swapchain. false (and a log line) on failure. */
bool vkr_init(SDL_Window *window);
/* One display refresh. px: a new frame (w x h, pitch in pixels, RGBA: R in the low byte), or NULL to show the last
 * one again. */
void vkr_frame(const uint32_t *px, int w, int h, int pitch, const VkrParams &p);
/* Where the last picture went in the window, in pixels: x, y, w, h. false before the first one. */
bool vkr_picture_rect(float r[4]);
void vkr_shutdown(void);

/* A picture drawn on the GPU by a game-side renderer (the Glide layer, runtime/glide/glide_vk.cpp). The scene function
 * runs on the main thread in every refresh, after the GPU finished the last one, with the refresh's command buffer
 * recording outside any render pass; it records its drawing and gives its picture (layout SHADER_READ_ONLY_OPTIMAL),
 * fresh when it drew a new one. cmd is VK_NULL_HANDLE when nothing is drawn this refresh (minimised window): it should
 * still take its frames. The newest of a scene picture and a host_present_rgba frame is shown. */
struct VkrDevice {
    PFN_vkGetInstanceProcAddr gipa;
    VkInstance inst;
    VkPhysicalDevice phys;
    VkDevice dev;
    uint32_t family;
    VkQueue queue;
};
struct VkrScenePicture {
    VkImageView view;
    uint32_t w, h;
    bool fresh;
};
typedef bool (*VkrSceneFn)(const VkrDevice &d, VkCommandBuffer cmd, VkrScenePicture *out);
void vkr_set_scene(VkrSceneFn fn);
bool vkr_ready(void);           /* the device is up (not headless, Vulkan loaded) */
VkrDevice vkr_device(void);     /* valid once vkr_ready() */
