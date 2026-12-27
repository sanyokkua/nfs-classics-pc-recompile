# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""Linear Executable (LE, DOS/4GW) loader: objects laid out at their preferred bases, fixups applied.

Written from the LE format description (IBM/Microsoft "LX - Linear eXecutable Module Format", the LE variant used by
DOS/4GW). Usage: python3 le.py <exe>  prints the header, objects, entry point and fixup statistics.
"""
import struct
import sys


class LE:
    def __init__(self, data):
        self.data = data
        self.hdr = struct.unpack_from('<I', data, 0x3c)[0]
        h = self.hdr
        if data[h:h + 2] != b'LE':
            raise ValueError('not an LE executable')
        u32 = lambda o: struct.unpack_from('<I', data, h + o)[0]
        self.page_size = u32(0x28)
        self.last_page = u32(0x2c)
        self.eip_obj, self.eip = u32(0x18), u32(0x1c)
        self.esp_obj, self.esp = u32(0x20), u32(0x24)
        self.n_pages = u32(0x14)
        obj_tab, n_obj = u32(0x40), u32(0x44)
        page_tab = u32(0x48)
        self.fixup_page_tab, self.fixup_rec_tab = u32(0x68), u32(0x6c)
        self.data_pages = u32(0x80)        # file offset of page 1 (absolute)
        self.objects = []
        for i in range(n_obj):
            vsize, base, flags, pidx, npages, _ = struct.unpack_from('<IIIIII', data, h + obj_tab + 24 * i)
            self.objects.append(dict(n=i + 1, vsize=vsize, base=base, flags=flags, page=pidx, npages=npages))
        # LE page table: 4 bytes per page, big-endian 24-bit page number + flags (LE differs from LX here)
        self.pages = []
        for i in range(self.n_pages):
            e = data[h + page_tab + 4 * i:h + page_tab + 4 * i + 4]
            self.pages.append(((e[0] << 16) | (e[1] << 8) | e[2], e[3]))

    def page_bytes(self, p):
        """Bytes of logical page p (1-based) as stored in the file."""
        num, _flags = self.pages[p - 1]
        off = self.data_pages + (num - 1) * self.page_size
        size = self.last_page if p == self.n_pages else self.page_size
        return self.data[off:off + size]

    def fixups(self, p):
        """Fixup records of page p (1-based): (src offset in page, kind, target object, target offset)."""
        h = self.hdr
        a, b = struct.unpack_from('<II', self.data, h + self.fixup_page_tab + 4 * (p - 1))
        q, end = h + self.fixup_rec_tab + a, h + self.fixup_rec_tab + b
        d = self.data
        out = []
        while q < end:
            src, flg = d[q], d[q + 1]
            q += 2
            stype = src & 0x0f
            if src & 0x20:
                cnt = d[q]; q += 1
                offs = None
            else:
                offs = [struct.unpack_from('<h', d, q)[0]]; q += 2
            if flg & 3 != 0:
                raise NotImplementedError('import/entry fixups (flags %02x)' % flg)
            if flg & 0x40:
                obj = struct.unpack_from('<H', d, q)[0]; q += 2
            else:
                obj = d[q]; q += 1
            if stype == 2:                       # 16-bit selector: no target offset
                toff = 0
            elif flg & 0x10:
                toff = struct.unpack_from('<I', d, q)[0]; q += 4
            else:
                toff = struct.unpack_from('<H', d, q)[0]; q += 2
            if offs is None:
                offs = list(struct.unpack_from('<%dh' % cnt, d, q)); q += 2 * cnt
            for o in offs:
                out.append((o, stype, obj, toff))
        return out

    def image(self):
        """Lay out every object at its preferred base and apply the fixups. Returns (lo, bytearray, stats)."""
        lo = min(o['base'] for o in self.objects)
        hi = max(o['base'] + max(o['vsize'], o['npages'] * self.page_size) for o in self.objects)
        img = bytearray(hi - lo)
        stats = {}
        for o in self.objects:
            for k in range(o['npages']):
                pb = self.page_bytes(o['page'] + k)
                at = o['base'] - lo + k * self.page_size
                img[at:at + len(pb)] = pb
        self.relocs = []                         # image addresses holding a 32-bit pointer (for the lifter)
        for o in self.objects:
            for k in range(o['npages']):
                page_va = o['base'] + k * self.page_size
                for off, stype, tobj, toff in self.fixups(o['page'] + k):
                    stats[stype] = stats.get(stype, 0) + 1
                    va = page_va + off
                    tgt = self.objects[tobj - 1]['base'] + toff
                    if stype == 7:               # 32-bit offset
                        if lo <= va and va + 4 <= hi:
                            struct.pack_into('<I', img, va - lo, tgt)
                            self.relocs.append(va)
                    elif stype == 8:             # 32-bit self-relative
                        if lo <= va and va + 4 <= hi:
                            struct.pack_into('<I', img, va - lo, (tgt - (va + 4)) & 0xffffffff)
                    elif stype == 6:             # 16:32 far pointer: offset written, selector left (flat model)
                        if lo <= va and va + 4 <= hi:
                            struct.pack_into('<I', img, va - lo, tgt)
                            self.relocs.append(va)
                    elif stype == 5:             # 16-bit offset (16-bit object)
                        if lo <= va and va + 2 <= hi:
                            struct.pack_into('<H', img, va - lo, toff & 0xffff)
                    elif stype == 2:             # 16-bit selector: flat model, left as is (the runtime's selector)
                        pass
                    else:
                        raise NotImplementedError('fixup source type %d' % stype)
        return lo, img, stats


def main(argv):
    le = LE(open(argv[1], 'rb').read())
    print('page size %d, pages %d, last page %d' % (le.page_size, le.n_pages, le.last_page))
    for o in le.objects:
        fl = o['flags']
        kind = ('code' if fl & 4 else 'data') + (' 32' if fl & 0x2000 else ' 16')
        print('object %d: base %08x vsize %08x pages %d..%d flags %04x %s' % (
            o['n'], o['base'], o['vsize'], o['page'], o['page'] + o['npages'] - 1, fl, kind))
    print('entry: object %d + %x = %08x; stack object %d + %x' % (
        le.eip_obj, le.eip, le.objects[le.eip_obj - 1]['base'] + le.eip, le.esp_obj, le.esp))
    lo, img, stats = le.image()
    print('image %08x..%08x, fixups by source type: %s, 32-bit pointers %d' % (
        lo, lo + len(img), stats, len(le.relocs)))


if __name__ == '__main__':
    main(sys.argv)
