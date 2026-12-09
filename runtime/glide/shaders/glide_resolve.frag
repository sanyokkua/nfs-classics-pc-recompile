#version 450
// SPDX-License-Identifier: GPL-3.0-or-later
// The Glide framebuffer as shown: the game's gamma (grGammaCorrectionValue), opaque.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 o;
layout(set = 1, binding = 0) uniform sampler2D src;
layout(push_constant) uniform PC { vec2 inv_size; float inv_gamma; int mode; } pc;
void main() {
    vec4 c = texelFetch(src, ivec2(gl_FragCoord.xy), 0);
    o = vec4(pow(c.rgb, vec3(pc.inv_gamma)), 1.0);
}
