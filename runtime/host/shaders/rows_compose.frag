#version 450
// SPDX-License-Identifier: GPL-3.0-or-later
// rows_vk: the picture's indices through the palette, under the game's 2D (overlay cells of k x k pixels, alpha 0 =
// the picture).
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 o;
layout(std430, set = 0, binding = 2) readonly buffer Tables { uint pal[256]; uint shade[256]; };
layout(std430, set = 0, binding = 4) readonly buffer Overlay { uint ov[]; };
layout(set = 0, binding = 5) uniform usampler2D idx;
layout(push_constant) uniform PC { vec2 inv_size; int first; int k; int ow; } pc;
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    uint c = ov[(p.y / pc.k) * pc.ow + p.x / pc.k];
    if ((c >> 24) == 0u) c = pal[texelFetch(idx, p, 0).r & 255u];
    o = vec4(unpackUnorm4x8(c).rgb, 1.0);
}
