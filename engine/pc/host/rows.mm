// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// rows.h on Metal, through the scene hook of picture.h. One pass draws the rows as instances into an 8-bit picture; a row that reads what is
// under it takes the pixel's own value from the tile (raster order: the rows before it are written). A second pass puts the indices through
// the palette, with the game's 2D over them. One refresh is on the GPU at a time (the window waits for it), so the buffers are used again.
// PC_ROWS_STATS=1: every 2 s the frames drawn, rows, arena bytes and the recording time.
#include "rows.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#include "../pc.h"
#include "host.h"
#include "picture.h"
#include "rows_test.h"

namespace
{
const char SHADERS[] = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Row { int y, x, n, mode, u, v, du, dv; uint tex, stride, lim, pad; };
struct Tables { uint pal[256]; uint shade[256]; };
struct Size { float2 inv; int k, ow; };
struct Point { float4 position [[position]]; uint row [[flat]]; };

vertex Point row_vertex(uint n [[vertex_id]], uint i [[instance_id]], constant Row *rows [[buffer(0)]], constant Size &size [[buffer(1)]])
{
    constant Row &r = rows[i];
    const float2 at = float2(r.x, r.y) + float2(n & 1 ? r.n : 0, n >> 1);
    return { float4(at.x * size.inv.x * 2 - 1, 1 - at.y * size.inv.y * 2, 0, 1), i };
}

struct Index { uint value [[color(0), raster_order_group(0)]]; };
fragment Index row_fragment(Point p [[stage_in]], constant Row *rows [[buffer(0)]], const device uchar *arena [[buffer(1)]],
                            constant Tables &tables [[buffer(2)]], Index under)
{
    constant Row &r = rows[p.row];
    const int j = int(p.position.x) - r.x, m = r.mode;
    uint t;
    if (m <= 2) {
        const int at = ((r.v + j * r.dv) >> 16) * int(r.stride) + ((r.u + j * r.du) >> 16);
        t = arena[r.tex + uint(clamp(at, 0, int(r.lim) - 1))];
    } else if (m <= 4) t = arena[r.tex + uint(j)];
    else t = uint(r.u) & 255;
    if ((m == 1 || m == 2 || m == 4) && t == 255) return under;
    if ((m == 2 && t == 254) || m == 6) t = tables.shade[under.value & 255];
    return { t };
}

vertex float4 compose_vertex(uint n [[vertex_id]]) { return float4(float((n << 1) & 2) * 2 - 1, 1 - float(n & 2) * 2, 0, 1); }
fragment float4 compose_fragment(float4 position [[position]], texture2d<uint> indices [[texture(0)]], constant Tables &tables [[buffer(0)]],
                                 const device uint *overlay [[buffer(1)]], constant Size &size [[buffer(2)]])
{
    const uint2 p = uint2(position.xy);
    uint c = overlay[(p.y / uint(size.k)) * uint(size.ow) + p.x / uint(size.k)];
    if ((c >> 24) == 0) c = tables.pal[indices.read(p).r & 255];
    return float4(unpack_unorm4x8_to_float(c).rgb, 1);
}
)MSL";

struct Size { float inv[2]; int32_t k, ow; };

int state;                              // 0 not asked, 1 up, -1 not available
id<MTLDevice> device;
id<MTLRenderPipelineState> p_rows, p_compose;
id<MTLTexture> indices, composed;
bool have_picture;
id<MTLBuffer> b_rows, b_arena, b_tables, b_overlay;

// frames: the game fills one, one waits for the main thread, the main thread copies one
enum { FREE, FILLING, READY, TAKEN };
struct Slot { RowsFrame f; int state; uint64_t seq; };
Slot slots[3];
std::mutex lock;
uint64_t sequence;

bool pipelines()
{
    NSError *problem = nil;
    id<MTLLibrary> lib = [device newLibraryWithSource:@(SHADERS) options:nil error:&problem];
    const auto make = [&](NSString *vertex, NSString *fragment, MTLPixelFormat format) -> id<MTLRenderPipelineState> {
        MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
        d.vertexFunction = [lib newFunctionWithName:vertex];
        d.fragmentFunction = [lib newFunctionWithName:fragment];
        d.colorAttachments[0].pixelFormat = format;
        return [device newRenderPipelineStateWithDescriptor:d error:&problem];
    };
    if (lib) {
        p_rows = make(@"row_vertex", @"row_fragment", MTLPixelFormatR8Uint);
        p_compose = make(@"compose_vertex", @"compose_fragment", MTLPixelFormatRGBA8Unorm);
    }
    if (!p_rows || !p_compose) fprintf(stderr, "[rows] Metal: %s\n", problem.localizedDescription.UTF8String);
    return p_rows && p_compose;
}

void fill(id<MTLBuffer> __strong &b, const void *data, size_t n)
{
    if (!b || b.length < n) b = [device newBufferWithLength:n + n / 2 + 65536 options:MTLResourceStorageModeShared];
    memcpy(b.contents, data, n);
}

id<MTLTexture> texture(int w, int h, MTLPixelFormat format)
{
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    d.storageMode = MTLStorageModePrivate;
    return [device newTextureWithDescriptor:d];
}

void write_shot(id<MTLCommandBuffer> commands, const char *path)
{
    const NSUInteger w = composed.width, h = composed.height;
    id<MTLBuffer> to = [device newBufferWithLength:w * h * 4 options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
    [blit copyFromTexture:composed sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1)
                 toBuffer:to destinationOffset:0 destinationBytesPerRow:w * 4 destinationBytesPerImage:0];
    [blit endEncoding];
    const std::string file = path;
    [commands addCompletedHandler:^(id<MTLCommandBuffer> done) {
        if (done.status != MTLCommandBufferStatusCompleted) { fprintf(stderr, "[rows] no shot: %s\n", done.error.localizedDescription.UTF8String); return; }
        FILE *f = fopen(file.c_str(), "wb");
        if (!f) return;
        fprintf(f, "P6\n%d %d\n255\n", (int)w, (int)h);
        std::vector<uint8_t> rgb(w * h * 3);
        const uint8_t *p = (const uint8_t *)to.contents;
        for (size_t i = 0; i < w * h; i++) memcpy(&rgb[i * 3], p + i * 4, 3);
        fwrite(rgb.data(), 1, rgb.size(), f);
        fclose(f);
    }];
}

void draw(id<MTLCommandBuffer> commands, const RowsFrame *f)
{
    if (!indices || indices.width != (NSUInteger)f->w || indices.height != (NSUInteger)f->h) {
        indices = texture(f->w, f->h, MTLPixelFormatR8Uint);
        composed = texture(f->w, f->h, MTLPixelFormatRGBA8Unorm);
        have_picture = false;
        fprintf(stderr, "[rows] GPU picture %d x %d\n", f->w, f->h);
    }
    static_assert(sizeof(RowsRow) == 48);
    fill(b_rows, f->rows, f->nrows * sizeof(RowsRow));
    fill(b_arena, f->arena, f->narena);
    uint32_t tables[512];
    memcpy(tables, f->pal, 1024);
    memcpy(tables + 256, f->shade, 1024);
    fill(b_tables, tables, sizeof tables);
    fill(b_overlay, f->overlay, (size_t)f->ow * (size_t)f->oh * 4);
    const Size size = { { 1.0f / (float)f->w, 1.0f / (float)f->h }, f->k, f->ow };

    MTLRenderPassDescriptor *d = [MTLRenderPassDescriptor renderPassDescriptor];
    d.colorAttachments[0].texture = indices;
    d.colorAttachments[0].loadAction = have_picture ? MTLLoadActionLoad : MTLLoadActionClear;      // a frame may draw only a part
    d.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> e = [commands renderCommandEncoderWithDescriptor:d];
    if (f->nrows) {
        [e setRenderPipelineState:p_rows];
        [e setVertexBuffer:b_rows offset:0 atIndex:0];
        [e setVertexBytes:&size length:sizeof size atIndex:1];
        [e setFragmentBuffer:b_rows offset:0 atIndex:0];
        [e setFragmentBuffer:b_arena offset:0 atIndex:1];
        [e setFragmentBuffer:b_tables offset:0 atIndex:2];
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:f->nrows];
    }
    [e endEncoding];

    d = [MTLRenderPassDescriptor renderPassDescriptor];
    d.colorAttachments[0].texture = composed;
    d.colorAttachments[0].loadAction = MTLLoadActionDontCare;
    d.colorAttachments[0].storeAction = MTLStoreActionStore;
    e = [commands renderCommandEncoderWithDescriptor:d];
    [e setRenderPipelineState:p_compose];
    [e setFragmentTexture:indices atIndex:0];
    [e setFragmentBuffer:b_tables offset:0 atIndex:0];
    [e setFragmentBuffer:b_overlay offset:0 atIndex:1];
    [e setFragmentBytes:&size length:sizeof size atIndex:2];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [e endEncoding];
    if (f->shot[0]) write_shot(commands, f->shot);
    have_picture = true;
}

void stats(const RowsFrame &f, uint64_t begun)
{
    static const bool on = pc_env("ROWS_STATS") != nullptr;
    static uint64_t since, rows, bytes;
    static unsigned frames;
    static double ms;
    if (!on) return;
    frames++, rows += f.nrows, bytes += f.narena, ms += (double)(host_ticks_ns() - begun) / 1e6;
    if (!since) since = begun;
    if (begun - since < 2000000000ull) return;
    fprintf(stderr, "[rows] GPU: %u frames in %.1f s, %.2f ms each to record (%d x %d), %llu rows and %llu arena bytes a frame\n", frames,
            (double)(begun - since) / 1e9, ms / frames, f.w, f.h, (unsigned long long)(rows / frames), (unsigned long long)(bytes / frames));
    since = begun, frames = 0, rows = bytes = 0, ms = 0;
}

bool scene(id<MTLCommandBuffer> commands, PictureScene *out)
{
    Slot *s = nullptr;
    {
        std::lock_guard<std::mutex> l(lock);
        for (Slot &x : slots)
            if (x.state == READY && (!s || x.seq > s->seq)) s = &x;
        if (s) {
            for (Slot &x : slots)
                if (x.state == READY) x.state = FREE;       // older than the one shown now: never drawn after it
            s->state = TAKEN;
        }
    }
    if (s) {
        const uint64_t begun = host_ticks_ns();
        if (commands) {
            draw(commands, &s->f);
            out->fresh = true;
            host_count_frame();
        }
        stats(s->f, begun);
        std::lock_guard<std::mutex> l(lock);
        s->state = FREE;
    }
    out->texture = have_picture ? composed : nil;
    return have_picture;
}

template <typename T> T *grow(T *p, uint32_t &cap, uint32_t need)
{
    if (need <= cap) return p;
    uint32_t c = cap ? cap : 1024;
    while (c < need) c *= 2;
    T *q = (T *)realloc(p, (size_t)c * sizeof(T));
    if (!q) abort();
    cap = c;
    return q;
}
}   // namespace

id<MTLTexture> rows_test_indices() { return indices; }

int rows_gpu_start(void)
{
    if (state) return state > 0;
    if (!picture_ready()) return 0;                 // not yet (the window comes up later) or none at all: asked again next time
    device = picture_device();
    state = pipelines() ? 1 : -1;
    if (state < 0) { fprintf(stderr, "[rows] drawing on the CPU\n"); return 0; }
    picture_set_scene(scene);
    fprintf(stderr, "[rows] drawing the race on the GPU\n");
    return 1;
}

RowsFrame *rows_gpu_begin(int w, int h, int k, int ow, int oh)
{
    Slot *s = nullptr;
    {
        std::lock_guard<std::mutex> l(lock);
        for (Slot &x : slots)                       // a free one, else the oldest not taken yet
            if (x.state == FREE) { s = &x; break; }
        if (!s)
            for (Slot &x : slots)
                if (x.state == READY && (!s || x.seq < s->seq)) s = &x;
        if (!s) return nullptr;
        s->state = FILLING;
    }
    RowsFrame &f = s->f;
    f.w = w, f.h = h, f.k = k, f.ow = ow, f.oh = oh;
    f.nrows = f.narena = 0;
    f.overlay = grow(f.overlay, f.cap_overlay, (uint32_t)(ow * oh));
    f.shot[0] = 0;
    return &f;
}

static void hand_back(RowsFrame *f, int to)
{
    std::lock_guard<std::mutex> l(lock);
    for (Slot &x : slots)
        if (&x.f == f) x.state = to, x.seq = ++sequence;
}
void rows_gpu_end(RowsFrame *f) { hand_back(f, READY); }
void rows_gpu_cancel(RowsFrame *f) { hand_back(f, FREE); }

RowsRow *rows_gpu_row(RowsFrame *f)
{
    f->rows = grow(f->rows, f->cap_rows, f->nrows + 1);
    RowsRow *r = &f->rows[f->nrows++];
    memset(r, 0, sizeof *r);
    return r;
}

uint32_t rows_gpu_bytes(RowsFrame *f, const uint8_t *src, uint32_t n)
{
    f->arena = grow(f->arena, f->cap_arena, f->narena + n + 4);
    const uint32_t at = f->narena;
    memcpy(f->arena + at, src, n);
    f->narena += n;
    return at;
}

void rows_cpu_draw(const RowsFrame *f, uint8_t *idx, uint32_t *rgba)
{
    for (uint32_t i = 0; i < f->nrows; i++) {
        const RowsRow &r = f->rows[i];
        if (r.y < 0 || r.y >= f->h) continue;
        for (int j = 0; j < r.n; j++) {
            if (r.x + j < 0 || r.x + j >= f->w) continue;
            uint8_t *d = idx + (size_t)r.y * (size_t)f->w + r.x + j;
            uint32_t t;
            if (r.mode <= ROWS_KEY_SHADE) {
                const int32_t u = (int32_t)((uint32_t)r.u + (uint32_t)j * (uint32_t)r.du), v = (int32_t)((uint32_t)r.v + (uint32_t)j * (uint32_t)r.dv);
                int32_t at = (v >> 16) * (int32_t)r.stride + (u >> 16);
                at = at < 0 ? 0 : at > (int32_t)r.lim - 1 ? (int32_t)r.lim - 1 : at;
                t = f->arena[r.tex + (uint32_t)at];
            } else if (r.mode <= ROWS_BYTES_KEY) t = f->arena[r.tex + (uint32_t)j];
            else t = (uint32_t)r.u & 255;
            if ((r.mode == ROWS_KEY || r.mode == ROWS_KEY_SHADE || r.mode == ROWS_BYTES_KEY) && t == 255) continue;
            if ((r.mode == ROWS_KEY_SHADE && t == 254) || r.mode == ROWS_SHADE) t = f->shade[*d];
            *d = (uint8_t)t;
        }
    }
    for (int y = 0; y < f->h; y++)
        for (int x = 0; x < f->w; x++) {
            uint32_t c = f->overlay[(size_t)(y / f->k) * (size_t)f->ow + (size_t)(x / f->k)];
            if (!(c >> 24)) c = f->pal[idx[(size_t)y * (size_t)f->w + (size_t)x]];
            rgba[(size_t)y * (size_t)f->w + (size_t)x] = c | 0xff000000u;
        }
}
