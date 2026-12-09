#version 450
// SPDX-License-Identifier: GPL-3.0-or-later
// Glide triangles on the GPU (glide_vk.cpp): vertices in framebuffer pixels. w = 1, so every value is interpolated
// linearly in screen space, as the Voodoo iterates them; the fragment shader divides s/w and t/w by 1/w per pixel.
layout(location = 0) in vec2 pos;
layout(location = 1) in vec4 col;       // r g b a, 0..255
layout(location = 2) in vec4 zwst;      // 1/z (0..65535), 1/w, s/w, t/w
layout(push_constant) uniform PC { vec2 inv_size; int state; int mode; } pc;
layout(location = 0) noperspective out vec4 v_col;
layout(location = 1) noperspective out vec4 v_zwst;
void main() {
    v_col = col;
    v_zwst = zwst;
    gl_Position = vec4(pos * pc.inv_size * 2.0 - 1.0, 0.5, 1.0);
}
