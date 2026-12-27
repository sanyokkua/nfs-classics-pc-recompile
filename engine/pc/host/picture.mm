// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// picture.h: enlarge -> bloom steps -> FXAA -> last pass into the window's texture -> the FPS meter.
#include "picture.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "core/fps_meter.h"
#include "picture_shaders.h"

namespace
{
struct Pass { float a[4], b[4], c[4], d[4], e[4], f[4], g[4]; };

id<MTLDevice> device;
id<MTLCommandQueue> queue;
std::atomic<bool> ready{ false };
id<MTLRenderPipelineState> p_scale, p_down, p_up, p_fxaa, p_plain, p_effects, p_box;

id<MTLTexture> frame;                   // the uploaded frame
bool uploaded;                          // since the last refresh
std::atomic<PictureSceneFn> scene{ nullptr };
bool scene_shown;                       // the newest picture came from the scene
id<MTLTexture> scene_texture;           // that picture; nil when an uploaded frame is shown
id<MTLTexture> scaled, smoothed, down[6], up[6];
float rect[4];

id<MTLRenderPipelineState> pipeline(id<MTLLibrary> lib, NSString *vertex, NSString *fragment, MTLPixelFormat format, bool effects, std::string &error)
{
    MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
    NSError *problem = nil;
    MTLFunctionConstantValues *k = [MTLFunctionConstantValues new];
    [k setConstantValue:&effects type:MTLDataTypeBool atIndex:0];
    d.vertexFunction = [lib newFunctionWithName:vertex];
    d.fragmentFunction = [lib newFunctionWithName:fragment constantValues:k error:&problem];
    d.colorAttachments[0].pixelFormat = format;
    id<MTLRenderPipelineState> s = d.fragmentFunction ? [device newRenderPipelineStateWithDescriptor:d error:&problem] : nil;
    if (!s) error = problem.localizedDescription.UTF8String ?: "a shader is missing";
    return s;
}

id<MTLTexture> target(id<MTLTexture> __strong &t, NSUInteger w, NSUInteger h, MTLPixelFormat format)
{
    if (!t || t.width != w || t.height != h) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:w height:h mipmapped:NO];
        d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        d.storageMode = MTLStorageModePrivate;
        t = [device newTextureWithDescriptor:d];
    }
    return t;
}

void run(id<MTLCommandBuffer> commands, id<MTLTexture> to, id<MTLRenderPipelineState> state, id<MTLTexture> from, const Pass &p, id<MTLTexture> second = nil)
{
    MTLRenderPassDescriptor *d = [MTLRenderPassDescriptor renderPassDescriptor];
    d.colorAttachments[0].texture = to;
    d.colorAttachments[0].loadAction = MTLLoadActionDontCare;
    d.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> e = [commands renderCommandEncoderWithDescriptor:d];
    [e setRenderPipelineState:state];
    [e setFragmentTexture:from atIndex:0];
    [e setFragmentTexture:second atIndex:1];
    [e setFragmentBytes:&p length:sizeof p atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [e endEncoding];
}

void place(const PictureParams &p, float aspect, int picture_h, float W, float H)
{
    float x = 0, y = 0, w = W, h = H;
    if (p.aspect != 1) {
        const float ar = aspect > 0 ? aspect : 4.0f / 3;
        const float base = (float)(p.base_h > 0 ? p.base_h : picture_h);
        w = H * ar;
        if (p.aspect == 2 && base > 0) {
            float k = std::floor(H / base);
            while (k >= 1 && std::round(base * k * ar) > W) k -= 1;
            if (k >= 1) { h = base * k; w = h * ar; }
        }
        if (w > W) { w = W; h = W / ar; }
        w = std::round(w);                      // whole pixels: 512 / 240 is not exact, and floor() would then lose one
        h = std::round(h);
        x = std::floor((W - w) * 0.5f);
        y = std::floor((H - h) * 0.5f);
    }
    rect[0] = x; rect[1] = y; rect[2] = w; rect[3] = h;
}

float of(const float (&steps)[4], int level) { return steps[std::clamp(level, 0, 3)]; }

// Halves the picture until it is about 16 lines high (at most 6 steps) and adds the steps up again. Returns the sum.
id<MTLTexture> make_bloom(id<MTLCommandBuffer> commands, id<MTLTexture> src, int &n)
{
    const auto size_of = [](Pass &p, id<MTLTexture> t) { p.a[0] = (float)t.width; p.a[1] = (float)t.height; };
    NSUInteger w = src.width, h = src.height;
    id<MTLTexture> from = src;
    for (n = 0; n < 6 && (n == 0 || h > 16); n++) {
        w = (w + 1) / 2;
        h = (h + 1) / 2;
        Pass p = {};
        size_of(p, from);
        if (n == 0) { p.b[0] = 1; p.b[1] = 0.8f; p.b[2] = 0.15f; }      // the bright part; a lower threshold veiled a day sky over everything
        run(commands, target(down[n], w, h, MTLPixelFormatRGBA16Float), p_down, from, p);
        from = down[n];
    }
    for (int i = n - 2; i >= 0; i--) {
        Pass p = {};
        size_of(p, from);
        run(commands, target(up[i], down[i].width, down[i].height, MTLPixelFormatRGBA16Float), p_up, from, p, down[i]);
        from = up[i];
    }
    return from;
}

void draw_boxes(id<MTLRenderCommandEncoder> e, const std::vector<FpsBox> &boxes, uint32_t argb)
{
    static_assert(sizeof(FpsBox) == 16);
    if (boxes.empty()) return;
    const float colour[4] = { (float)(argb >> 16 & 255) / 255, (float)(argb >> 8 & 255) / 255, (float)(argb & 255) / 255, 1 };
    [e setVertexBytes:boxes.data() length:boxes.size() * sizeof(FpsBox) atIndex:0];        // two numbers: at most 78 boxes, below 4 KB
    [e setFragmentBytes:colour length:sizeof colour atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:boxes.size()];
}

void draw_meter(id<MTLRenderCommandEncoder> e, const PictureParams &p, float W, float H)
{
    const FpsLayout l = fps_layout(p.fps_rate, p.fps_slowest, p.fps_corner, p.fps_size, { (int)rect[0], (int)rect[1], (int)rect[2], (int)rect[3] });
    const float window[2] = { W, H };
    [e setRenderPipelineState:p_box];
    [e setViewport:{ 0, 0, W, H, 0, 1 }];
    [e setVertexBytes:window length:sizeof window atIndex:1];
    draw_boxes(e, l.edge, 0xFF101010);
    draw_boxes(e, l.rate, fps_rate_colour(p.fps_rate));
    draw_boxes(e, l.time, 0xFFE0E0E0);
}
}   // namespace

void picture_set_scene(PictureSceneFn fn) { scene = fn; }
bool picture_ready() { return ready; }
id<MTLDevice> picture_device() { return device; }
id<MTLCommandQueue> picture_queue() { return queue; }

bool picture_start(MTLPixelFormat format, std::string &error)
{
    device = MTLCreateSystemDefaultDevice();
    if (!device) { error = "this Mac has no Metal graphics"; return false; }
    queue = [device newCommandQueue];
    NSError *problem = nil;
    id<MTLLibrary> lib = [device newLibraryWithSource:@(PICTURE_SHADERS) options:nil error:&problem];
    if (!lib) { error = problem.localizedDescription.UTF8String; return false; }
    const auto make = [&](NSString *fragment, MTLPixelFormat f, bool effects = false) { return pipeline(lib, @"quad_vertex", fragment, f, effects, error); };
    p_scale = make(@"scale_fragment", MTLPixelFormatRGBA8Unorm);
    p_fxaa = make(@"fxaa_fragment", MTLPixelFormatRGBA8Unorm);
    p_down = make(@"down_fragment", MTLPixelFormatRGBA16Float);
    p_up = make(@"up_fragment", MTLPixelFormatRGBA16Float);
    p_plain = make(@"final_fragment", format);
    p_effects = make(@"final_fragment", format, true);
    p_box = pipeline(lib, @"box_vertex", @"box_fragment", format, false, error);
    ready = p_scale && p_fxaa && p_down && p_up && p_plain && p_effects && p_box;
    return ready;
}

void picture_upload(const uint32_t *px, int w, int h, int pitch)
{
    if (!px || w <= 0 || h <= 0) return;
    if (!frame || frame.width != (NSUInteger)w || frame.height != (NSUInteger)h) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
        d.storageMode = MTLStorageModeShared;
        frame = [device newTextureWithDescriptor:d];
    }
    [frame replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h) mipmapLevel:0 withBytes:px bytesPerRow:(NSUInteger)pitch * 4];
    uploaded = true;
}

bool picture_scene_size(int *w, int *h)
{
    if (!scene_texture || scene_texture.pixelFormat != MTLPixelFormatRGBA8Unorm) return false;
    *w = (int)scene_texture.width, *h = (int)scene_texture.height;
    return true;
}

void picture_scene_read(int x, int y, int w, int h, uint32_t *out)
{
    const NSUInteger row = (NSUInteger)w * 4, size = row * (NSUInteger)h;
    id<MTLBuffer> b = [device newBufferWithLength:size options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> c = [queue commandBuffer];
    id<MTLBlitCommandEncoder> e = [c blitCommandEncoder];
    [e copyFromTexture:scene_texture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake((NSUInteger)x, (NSUInteger)y, 0) sourceSize:MTLSizeMake((NSUInteger)w, (NSUInteger)h, 1)
              toBuffer:b destinationOffset:0 destinationBytesPerRow:row destinationBytesPerImage:size];
    [e endEncoding];
    [c commit];
    [c waitUntilCompleted];
    memcpy(out, b.contents, size);
}

void picture_draw(id<MTLCommandBuffer> commands, id<MTLTexture> to, const PictureParams &given)
{
    PictureScene s = {};
    const PictureSceneFn fn = scene;
    const bool have = fn && fn(commands, &s) && s.texture;
    if (uploaded) scene_shown = false;
    if (have && s.fresh) scene_shown = true;
    uploaded = false;
    scene_texture = have && scene_shown ? s.texture : nil;
    if (!commands || !to) return;

    id<MTLTexture> src = have && scene_shown ? s.texture : frame;
    const float W = (float)to.width, H = (float)to.height;
    Pass fin = {};
    id<MTLTexture> last = nil, bloom = nil;
    bool effects = false;
    if (src) {
        PictureParams p = given;
        if (have && scene_shown) {
            p.display_aspect = s.shape > 0 ? s.shape : (float)src.width / (float)src.height;
            if (s.lines > 0) p.base_h = s.lines;
        }
        place(p, p.display_aspect, (int)src.height, W, H);
        const NSUInteger w = (NSUInteger)std::max(1.0f, rect[2]), h = (NSUInteger)std::max(1.0f, rect[3]);
        Pass a = {};
        a.a[0] = (float)src.width; a.a[1] = (float)src.height;
        a.b[0] = (float)p.filter; a.b[1] = (float)w; a.b[2] = (float)h;
        run(commands, target(scaled, w, h, MTLPixelFormatRGBA8Unorm), p_scale, src, a);
        last = scaled;
        if (p.bloom > 0 || p.flare > 0) {
            int n = 0;
            bloom = make_bloom(commands, src, n);
            fin.d[0] = (float)bloom.width; fin.d[1] = (float)bloom.height;
            fin.b[1] = of({ 0, 0.5f, 0.9f, 1.4f }, p.bloom) / (float)n;         // the way up sums n steps
            fin.g[3] = of({ 0, 0.35f, 0.7f, 1.1f }, p.flare) / (float)n;
        }
        if (p.fxaa) {
            Pass f = {};
            f.a[0] = (float)w; f.a[1] = (float)h;
            run(commands, target(smoothed, w, h, MTLPixelFormatRGBA8Unorm), p_fxaa, scaled, f);
            last = smoothed;
        }
        fin.a[0] = (float)w; fin.a[1] = (float)h;
        fin.b[0] = of({ 0, 0.35f, 0.65f, 1 }, p.sharpen);
        fin.b[2] = p.color == 1 ? 0.35f : 0;
        fin.c[0] = (float)p.crt;
        fin.c[1] = (float)(p.base_h > 0 ? p.base_h : (int)src.height);          // scanlines: the game's lines, not an enlarged frame's
        fin.c[2] = std::max(p.crt ? 0.28f : 0, of({ 0, 0.12f, 0.22f, 0.32f }, p.vignette));
        static uint32_t seed;
        fin.c[3] = (float)(seed++ & 1023);                                      // the grain moves every refresh
        const auto step = [](int v) { return (float)std::clamp(v, -3, 3); };
        fin.e[0] = step(p.brightness) * 0.08f;
        fin.e[1] = step(p.contrast) * 0.08f;
        fin.e[2] = step(p.saturation) * (p.saturation < 0 ? 0.3f : 0.15f);
        fin.e[3] = 1 + step(p.gamma) * 0.08f;
        const float balance[5][4] = { { 1, 1, 1, 0 }, { 1, 1, 1, 0 }, { 1.06f, 1.01f, 0.92f, 0 }, { 0.93f, 1, 1.07f, 0 }, { 1.03f, 1, 0.97f, 0.6f } };
        memcpy(fin.f, balance[std::clamp(p.color, 0, 4)], sizeof fin.f);
        const float warm[3] = { 0.15f, 0.02f, -0.25f };                         // the other ports' Warmth, 20 % a step
        for (int i = 0; i < 3; i++) fin.f[i] *= 1 + step(p.warmth) * 0.2f * warm[i];
        if (p.color == 4) fin.e[2] += 0.1f;
        fin.g[0] = of({ 0, 1.5f, 3, 5 }, p.chromatic) * (float)h / 1080;
        fin.g[1] = of({ 0, 0.035f, 0.065f, 0.1f }, p.grain);
        fin.g[2] = of({ 0, 0.02f, 0.035f, 0.05f }, p.deband);
        effects = p.sharpen || p.bloom || p.flare || p.color || p.crt || p.vignette || p.brightness || p.contrast || p.saturation || p.gamma || p.warmth ||
                  p.chromatic || p.grain || p.deband;
    }
    MTLRenderPassDescriptor *d = [MTLRenderPassDescriptor renderPassDescriptor];
    d.colorAttachments[0].texture = to;
    d.colorAttachments[0].loadAction = MTLLoadActionClear;
    d.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    d.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> e = [commands renderCommandEncoderWithDescriptor:d];
    if (last) {
        [e setRenderPipelineState:effects ? p_effects : p_plain];
        [e setViewport:{ rect[0], rect[1], (double)last.width, (double)last.height, 0, 1 }];
        [e setFragmentTexture:last atIndex:0];
        [e setFragmentTexture:bloom ?: last atIndex:1];
        [e setFragmentBytes:&fin length:sizeof fin atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        if (given.fps) draw_meter(e, given, W, H);
    }
    [e endEncoding];
}

bool picture_rect(float r[4])
{
    if (rect[2] <= 0 || rect[3] <= 0) return false;
    memcpy(r, rect, sizeof rect);
    return true;
}
