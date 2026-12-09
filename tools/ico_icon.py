#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The app icon from the game's own .ico on the player's disc (no game art ships in this repo or the DMG).

    ico_icon.py <file.ico> <iconset dir>

Reads the largest uncompressed (BMP/DIB, 4/8/24/32-bit) image of the .ico and writes the PNGs of an .iconset (16 to 512 pt, 1x
and 2x; `iconutil -c icns` makes the .icns). A small icon is scaled up with nearest neighbour by whole factors (the
original's pixels stay crisp), down with a box average. Standard library only (Apple's /usr/bin/python3).
"""
import os
import struct
import sys
import zlib


def read_ico(data):
    """(width, height, rows of (r, g, b, a)) of the largest DIB image in an .ico."""
    reserved, kind, count = struct.unpack_from("<HHH", data, 0)
    if reserved != 0 or kind != 1 or not count:
        raise ValueError("not an .ico")
    best = max((struct.unpack_from("<BBBBHHII", data, 6 + 16 * i) for i in range(count)),
               key=lambda e: (e[0] or 256) * (e[1] or 256))
    size, off = best[6], best[7]
    dib = data[off:off + size]
    hdr, w, h2, _planes, bpp, comp = struct.unpack_from("<IiiHHI", dib, 0)
    h = h2 // 2                                  # the height counts the AND mask too
    if comp != 0 or bpp not in (4, 8, 24, 32):
        raise ValueError("an .ico image format this reader does not handle (%d bpp, compression %d)" % (bpp, comp))
    ncol = struct.unpack_from("<I", dib, 32)[0] or (1 << bpp if bpp <= 8 else 0)
    pal = [struct.unpack_from("<BBB", dib, hdr + 4 * i)[::-1] for i in range(ncol)]   # BGRX -> RGB
    p = hdr + 4 * ncol
    stride = ((w * bpp + 31) // 32) * 4
    rows = []
    for y in range(h):                           # bottom-up
        row = dib[p + (h - 1 - y) * stride:p + (h - y) * stride]
        out = []
        for x in range(w):
            if bpp == 4:
                out.append(pal[(row[x // 2] >> (0 if x & 1 else 4)) & 15] + (255,))
            elif bpp == 8:
                out.append(pal[row[x]] + (255,))
            elif bpp == 24:
                out.append((row[3 * x + 2], row[3 * x + 1], row[3 * x], 255))
            else:
                out.append((row[4 * x + 2], row[4 * x + 1], row[4 * x], row[4 * x + 3]))
        rows.append(out)
    if bpp != 32:                                # the AND mask: 1 = transparent
        mp = p + stride * h
        mstride = ((w + 31) // 32) * 4
        for y in range(h):
            mrow = dib[mp + (h - 1 - y) * mstride:mp + (h - y) * mstride]
            for x in range(w):
                if mrow[x // 8] >> (7 - x % 8) & 1:
                    rows[y][x] = rows[y][x][:3] + (0,)
    return w, h, rows


def scale(rows, size):
    h, w = len(rows), len(rows[0])
    if size >= w:
        k = max(1, size // w)                    # whole factors: nearest neighbour, then centred on a transparent square
        big = [[px for px in r for _ in range(k)] for r in rows for _ in range(k)]
        pad = (size - w * k) // 2
        blank = [(0, 0, 0, 0)] * size
        out = [list(blank) for _ in range(pad)]
        out += [[(0, 0, 0, 0)] * pad + r + [(0, 0, 0, 0)] * (size - pad - len(r)) for r in big]
        return out + [list(blank) for _ in range(size - len(out))]
    k = w // size                                # box average (w is a multiple of size for 32 -> 16)
    out = []
    for y in range(size):
        row = []
        for x in range(size):
            px = [rows[y * k + j][x * k + i] for j in range(k) for i in range(k)]
            a = sum(q[3] for q in px)
            row.append(tuple(sum(q[c] * q[3] for q in px) // a for c in range(3)) + (a // len(px),) if a else (0, 0, 0, 0))
        out.append(row)
    return out


def write_png(path, rows):
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    h, w = len(rows), len(rows[0])
    raw = b"".join(b"\0" + bytes(v for p in r for v in p) for r in rows)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main(argv):
    if len(argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    with open(argv[1], "rb") as f:
        w, h, rows = read_ico(f.read())
    if w != h:
        raise ValueError("a non-square icon")
    os.makedirs(argv[2], exist_ok=True)
    for pt in (16, 32, 128, 256, 512):
        for mult in (1, 2):
            px = pt * mult
            if px < w and w % px:
                continue                         # no clean reduction: the next size up serves
            write_png(os.path.join(argv[2], "icon_%dx%d%s.png" % (pt, pt, "@2x" if mult == 2 else "")), scale(rows, px))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
