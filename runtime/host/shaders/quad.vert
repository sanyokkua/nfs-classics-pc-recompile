#version 450
// SPDX-License-Identifier: GPL-3.0-or-later
// A full-viewport triangle; the viewport (set per frame) is the picture's rectangle. uv 0..1 over the picture.
layout(location = 0) out vec2 uv;
void main() {
    vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
