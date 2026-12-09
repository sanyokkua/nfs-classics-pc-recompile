#version 450
// SPDX-License-Identifier: GPL-3.0-or-later
// rows_vk: one row of pixels (RowsRow, rows_vk.h) per instance, as two triangles covering x .. x + n, y .. y + 1.
struct Row { int y, x, n, mode, u, v, du, dv; uint tex, stride, lim, pad; };
layout(std430, set = 0, binding = 0) readonly buffer Rows { Row rows[]; };
layout(push_constant) uniform PC { vec2 inv_size; int first; int k; int ow; } pc;
layout(location = 0) flat out int ri;
void main() {
    int i = pc.first + gl_InstanceIndex;
    Row r = rows[i];
    int c = gl_VertexIndex;
    float x = float((c == 1 || c == 2 || c == 4) ? r.x + r.n : r.x);
    float y = float((c == 2 || c == 4 || c == 5) ? r.y + 1 : r.y);
    gl_Position = vec4(vec2(x, y) * pc.inv_size * 2.0 - 1.0, 0.0, 1.0);
    ri = i;
}
