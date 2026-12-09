#version 450
// SPDX-License-Identifier: GPL-3.0-or-later
// rows_vk: the index a row writes at this pixel, as the game's span routines compute it (modes in rows_vk.h).
struct Row { int y, x, n, mode, u, v, du, dv; uint tex, stride, lim, pad; };
layout(std430, set = 0, binding = 0) readonly buffer Rows { Row rows[]; };
layout(std430, set = 0, binding = 1) readonly buffer Arena { uint words[]; };
layout(std430, set = 0, binding = 2) readonly buffer Tables { uint pal[256]; uint shade[256]; };
layout(input_attachment_index = 0, set = 0, binding = 3) uniform usubpassInput dst;
layout(location = 0) flat in int ri;
layout(location = 0) out uint o;
uint at(uint a) { return (words[a >> 2] >> ((a & 3u) * 8u)) & 255u; }
void main() {
    Row r = rows[ri];
    int j = int(gl_FragCoord.x) - r.x;
    int m = r.mode;
    uint t;
    if (m <= 2) {
        int ix = ((r.v + j * r.dv) >> 16) * int(r.stride) + ((r.u + j * r.du) >> 16);
        t = at(r.tex + uint(clamp(ix, 0, int(r.lim) - 1)));
    } else if (m <= 4) {
        t = at(r.tex + uint(j));
    } else {
        t = uint(r.u) & 255u;
    }
    if ((m == 1 || m == 2 || m == 4) && t == 255u) discard;
    if ((m == 2 && t == 254u) || m == 6) t = shade[subpassLoad(dst).r & 255u];
    o = t;
}
