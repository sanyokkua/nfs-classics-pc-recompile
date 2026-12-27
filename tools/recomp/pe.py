# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""PE32 (Windows i386) loader: sections at their RVAs, base relocations, imports (IAT slot -> dll!name).

Written from Microsoft's PE/COFF specification. Usage: python3 pe.py <exe>
"""
import struct
import sys


class PE:
    def __init__(self, data):
        self.data = data
        pe = struct.unpack_from('<I', data, 0x3c)[0]
        if data[pe:pe + 4] != b'PE\0\0':
            raise ValueError('not a PE executable')
        self.machine, nsec, self.timestamp, _, _, optsz, _ = struct.unpack_from('<HHIIIHH', data, pe + 4)
        o = pe + 24
        self.entry_rva = struct.unpack_from('<I', data, o + 16)[0]
        self.base = struct.unpack_from('<I', data, o + 28)[0]
        self.size_of_image = struct.unpack_from('<I', data, o + 56)[0]
        self.dirs = [struct.unpack_from('<II', data, o + 96 + 8 * i) for i in range(16)]
        self.sections = []
        for i in range(nsec):
            s = o + optsz + 40 * i
            name = data[s:s + 8].rstrip(b'\0').decode('latin1')
            vs, va, rs, ra = struct.unpack_from('<IIII', data, s + 8)
            fl = struct.unpack_from('<I', data, s + 36)[0]
            self.sections.append(dict(name=name, va=va, vsize=vs, raw=ra, rsize=rs, flags=fl))

    def image(self, base=None):
        """(lo, bytearray, relocs, imports): the image at its preferred base, or relocated to `base` (a DLL that shares
        the executable's preferred base), the addresses of 32-bit pointers (HIGHLOW base relocations) and
        {IAT slot address: 'dll!name'}. self.exports becomes {name: address}."""
        # Watcom writes vsize 0: the section's extent is then its raw size (rounded) up to the next section
        secs = sorted(self.sections, key=lambda s: s['va'])
        for k, s in enumerate(secs):
            if not s['vsize']:
                nxt = secs[k + 1]['va'] if k + 1 < len(secs) else s['va'] + ((s['rsize'] + 0xfff) & ~0xfff)
                s['vsize'] = nxt - s['va']
        size = max(s['va'] + s['vsize'] for s in secs)
        img = bytearray(size)
        img[0:0x400] = self.data[0:0x400]
        for s in secs:
            if not s['raw']:        # uninitialised data (.bss): a raw size but no file data
                continue
            n = min(s['rsize'], s['vsize'])
            img[s['va']:s['va'] + n] = self.data[s['raw']:s['raw'] + n]
        u32 = lambda rva: struct.unpack_from('<I', img, rva)[0]
        relocs = []
        rva, size_r = self.dirs[5]
        end = rva + size_r
        while rva < end:
            page, blk = struct.unpack_from('<II', img, rva)
            if not blk:
                break
            for k in range((blk - 8) // 2):
                e = struct.unpack_from('<H', img, rva + 8 + 2 * k)[0]
                if e >> 12 == 3:
                    relocs.append(self.base + page + (e & 0xfff))
                elif e >> 12 != 0:
                    raise NotImplementedError('base relocation type %d' % (e >> 12))
            rva += blk
        delta = 0 if base is None else (base - self.base) & 0xffffffff
        if delta:
            for r in relocs:
                o = r - self.base
                v = (struct.unpack_from('<I', img, o)[0] + delta) & 0xffffffff
                struct.pack_into('<I', img, o, v)
            relocs = [(r + delta) & 0xffffffff for r in relocs]
            self.base = base
        self.exports = {}
        erva, esize = self.dirs[0]
        if erva and esize:
            n, fa, na, oa = struct.unpack_from('<I', img, erva + 24)[0], *struct.unpack_from('<III', img, erva + 28)
            for k in range(n):
                nm = struct.unpack_from('<I', img, na + 4 * k)[0]
                ordi = struct.unpack_from('<H', img, oa + 2 * k)[0]
                f = struct.unpack_from('<I', img, fa + 4 * ordi)[0]
                self.exports[bytes(img[nm:img.index(b'\0', nm)]).decode()] = self.base + f
        imports = {}
        rva = self.dirs[1][0]
        while True:
            ilt, _, _, nm, iat = struct.unpack_from('<IIIII', img, rva)
            rva += 20
            if not nm:
                break
            dll = bytes(img[nm:img.index(b'\0', nm)]).decode().lower()
            q, slot = ilt or iat, iat
            while True:
                e = u32(q)
                if not e:
                    break
                if e & 0x80000000:
                    name = '#%d' % (e & 0xffff)
                else:
                    name = bytes(img[e + 2:img.index(b'\0', e + 2)]).decode()
                imports[self.base + slot] = '%s!%s' % (dll, name)
                q += 4
                slot += 4
        self.code = [(self.base + s['va'], self.base + s['va'] + s['vsize']) for s in secs if s['flags'] & 0x20]
        return self.base, img, relocs, imports


def main(argv):
    pe = PE(open(argv[1], 'rb').read())
    lo, img, relocs, imports = pe.image()
    for s in pe.sections:
        print('%-8s va %06x vsize %06x flags %08x' % (s['name'], s['va'], s['vsize'], s['flags']))
    print('base %08x entry %08x, %d relocations, %d imports, code %s' % (
        lo, lo + pe.entry_rva, len(relocs), len(imports), ', '.join('%08x-%08x' % c for c in pe.code)))


if __name__ == '__main__':
    main(sys.argv)
