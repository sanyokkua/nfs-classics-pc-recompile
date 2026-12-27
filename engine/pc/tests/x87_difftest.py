# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""x87 instruction test: every x87 encoding the lifter handles, lifted to C and run against Unicorn on the original
bytes (test-only dependency, GPL-2.0, not shipped).

    python3 tests/x87_difftest.py [trials per form]     (needs capstone and unicorn; exit 1 on a difference)

Each case is a tiny function: fninit; four values loaded (st0..st3 = d3 d2 d1 d0); the instruction under test (memory
operands at [ebx+0x10] (32-bit), [ebx+0x20] (64-bit), [ebx+0x30] (80-bit)); then every value left on the stack is
stored as a double, the status word too. Both runs must write the same bytes. The lifter computes in double precision:
single operations on values that are exact doubles round once in both (the 80-bit result stored as a double rounds the
same way), so the results must be equal bit for bit; the transcendental ones (fsin...) are compared within 1e-12.
"""
import ctypes
import os
import random
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(ROOT, '..', '..', '..', 'tools', 'recomp'))
import unicorn  # noqa: E402
from unicorn import x86_const as U  # noqa: E402

import x86lift  # noqa: E402
import x86scan  # noqa: E402

CODE, DATA, STACK = 0x401000, 0x500000, 0x600000
MAGIC = 0xDEAD0000


def modrm_mem(reg, disp):
    return bytes([0x40 | reg << 3 | 3, disp])          # [ebx + disp8]


def cases():
    """(name, bytes, stack delta, inexact)"""
    out = []
    ops = ['add', 'mul', 'com', 'comp', 'sub', 'subr', 'div', 'divr']
    for r in range(8):
        for i in range(4):
            d = -1 if r == 3 else 0
            out.append(('f%s st(0), st(%d)' % (ops[r], i), bytes([0xd8, 0xc0 | r << 3 | i]), d, False))
            if r not in (2, 3):
                out.append(('dc %s st(%d)' % (ops[r], i), bytes([0xdc, 0xc0 | r << 3 | i]), 0, False))
                if i:
                    out.append(('de %sp st(%d)' % (ops[r], i), bytes([0xde, 0xc0 | r << 3 | i]), -1, False))
        out.append(('f%s m32' % ops[r], bytes([0xd8]) + modrm_mem(r, 0x10), -1 if r == 3 else 0, False))
        out.append(('f%s m64' % ops[r], bytes([0xdc]) + modrm_mem(r, 0x20), -1 if r == 3 else 0, False))
        out.append(('fi%s m32' % ops[r], bytes([0xda]) + modrm_mem(r, 0x10), -1 if r == 3 else 0, False))
        out.append(('fi%s m16' % ops[r], bytes([0xde]) + modrm_mem(r, 0x10), -1 if r == 3 else 0, False))
    for i in range(4):
        out.append(('fld st(%d)' % i, bytes([0xd9, 0xc0 | i]), 1, False))
        out.append(('fxch st(%d)' % i, bytes([0xd9, 0xc8 | i]), 0, False))
        out.append(('fst st(%d)' % i, bytes([0xdd, 0xd0 | i]), 0, False))
        out.append(('fstp st(%d)' % i, bytes([0xdd, 0xd8 | i]), -1, False))
        out.append(('fucom st(%d)' % i, bytes([0xdd, 0xe0 | i]), 0, False))
        out.append(('fucomp st(%d)' % i, bytes([0xdd, 0xe8 | i]), -1, False))
    out += [('fcompp', b'\xde\xd9', -2, False), ('fucompp', b'\xda\xe9', -2, False),
            ('fchs', b'\xd9\xe0', 0, False), ('fabs', b'\xd9\xe1', 0, False), ('ftst', b'\xd9\xe4', 0, False),
            ('fld1', b'\xd9\xe8', 1, False), ('fldz', b'\xd9\xee', 1, False), ('fsqrt', b'\xd9\xfa', 0, False),
            ('frndint', b'\xd9\xfc', 0, False), ('fsin', b'\xd9\xfe', 0, True), ('fcos', b'\xd9\xff', 0, True),
            ('fpatan', b'\xd9\xf3', -1, True), ('fptan', b'\xd9\xf2', 1, True), ('fsincos', b'\xd9\xfb', 1, True), ('fscale', b'\xd9\xfd', 0, False),
            ('fld m32', b'\xd9' + modrm_mem(0, 0x10), 1, False), ('fst m32', b'\xd9' + modrm_mem(2, 0x10), 0, False),
            ('fstp m32', b'\xd9' + modrm_mem(3, 0x10), -1, False), ('fld m64', b'\xdd' + modrm_mem(0, 0x20), 1, False),
            ('fst m64', b'\xdd' + modrm_mem(2, 0x20), 0, False), ('fstp m64', b'\xdd' + modrm_mem(3, 0x20), -1, False),
            ('fld m80', b'\xdb' + modrm_mem(5, 0x30), 1, False), ('fstp m80', b'\xdb' + modrm_mem(7, 0x30), -1, False),
            ('fild m16', b'\xdf' + modrm_mem(0, 0x10), 1, False), ('fild m32', b'\xdb' + modrm_mem(0, 0x10), 1, False),
            ('fild m64', b'\xdf' + modrm_mem(5, 0x20), 1, False), ('fist m16', b'\xdf' + modrm_mem(2, 0x10), 0, False),
            ('fistp m16', b'\xdf' + modrm_mem(3, 0x10), -1, False), ('fist m32', b'\xdb' + modrm_mem(2, 0x10), 0, False),
            ('fistp m32', b'\xdb' + modrm_mem(3, 0x10), -1, False), ('fistp m64', b'\xdf' + modrm_mem(7, 0x20), -1, False),
            ('fnstsw ax', b'\xdf\xe0', 0, False), ('fnstcw m16', b'\xd9' + modrm_mem(7, 0x10), 0, False)]
    return out


def program(insn, delta):
    p = b'\xdb\xe3'                                    # fninit
    p += b'\xbb' + struct.pack('<I', DATA)             # mov ebx, DATA
    for k in range(4):
        p += b'\xd9' + modrm_mem(0, 4 * k)             # fld dword [ebx + 4k]
    p += insn
    for k in range(4 + delta):
        p += b'\xdd' + modrm_mem(3, 0x40 + 8 * k)      # fstp qword [ebx + 0x40 + 8k]
    p += b'\xdd' + modrm_mem(7, 0x14)                  # fnstsw [ebx + 0x14]
    p += b'\xa3' + struct.pack('<I', DATA + 0x18)      # mov [DATA + 0x18], eax
    return p + b'\xc3'


HARNESS = r'''
uint8_t *M;
void x86_divide_error(X86 *c) { (void)c; }
x86_fn x86_lookup(uint32_t a) { (void)a; return 0; }
void x86_call_indirect(X86 *c, uint32_t a) { (void)c; (void)a; }
void x86_int(X86 *c, uint8_t n) { (void)c; (void)n; }
uint32_t x86_in(X86 *c, uint16_t p, int s) { (void)c; (void)p; (void)s; return 0; }
void x86_out(X86 *c, uint16_t p, uint32_t v, int s) { (void)c; (void)p; (void)v; (void)s; }
void x86_cli(X86 *c) { (void)c; }
void x86_sti(X86 *c) { (void)c; }
void x86_unhandled(X86 *c, uint32_t a, const char *w) { (void)c; (void)a; (void)w; }
void x86_poll(X86 *c) { (void)c; }
volatile int x86_poll_flag;
__thread uint32_t x86_fs_base, x86_gs_base;
static X86 ctx;
void run(int k, uint8_t *mem) {
    M = mem;
    memset(&ctx, 0, sizeof ctx);
    ctx.r[ESP] = 0x600000 - 0x100;
    M[ctx.r[ESP]] = 0;
    table[k](&ctx);
}
'''


def main(argv):
    trials = int(argv[1]) if len(argv) > 1 else 40
    cs = cases()
    funcs = []
    srcs = []
    for k, (name, insn, delta, _) in enumerate(cs):
        code = program(insn, delta)
        img = bytearray(0x1000) + code + bytes(64)
        im = x86scan.Image(CODE - 0x1000, img, [(CODE, CODE + len(code))], [], {}, 'pe')
        lf = x86lift.Lifter(im, {CODE}, {})
        c = lf.function(CODE).replace('f_%08x' % CODE, 'case_%d' % k)
        srcs.append(c)
        funcs.append(code)
    src = (x86lift.HEADER + '\n'.join('void case_%d(X86 *c);' % k for k in range(len(cs))) + '\n' + '\n'.join(srcs) +
           '\nstatic void (*table[])(X86 *) = {%s};\n' % ', '.join('case_%d' % k for k in range(len(cs))) + HARNESS)
    tmp = tempfile.mkdtemp()
    cpath, lib = os.path.join(tmp, 'x87.c'), os.path.join(tmp, 'x87.dylib')
    open(cpath, 'w').write(src)
    subprocess.check_call(['clang', '-O1', '-w', '-shared', '-fPIC', '-I', os.path.join(ROOT, '..', 'x86'),
                           cpath, '-o', lib])
    so = ctypes.CDLL(lib)
    mem = ctypes.create_string_buffer(0x700000)

    uc = unicorn.Uc(unicorn.UC_ARCH_X86, unicorn.UC_MODE_32)
    uc.mem_map(0, 0x700000)
    assert len(cs) * 0x100 < DATA - CODE
    gdt = 0x00680000
    uc.mem_write(gdt, (0).to_bytes(8, 'little') + (0x00cf9a000000ffff).to_bytes(8, 'little') +
                 (0x00cf92000000ffff).to_bytes(8, 'little'))
    uc.reg_write(U.UC_X86_REG_GDTR, (0, gdt, 3 * 8 - 1, 0))
    for sr in (U.UC_X86_REG_SS, U.UC_X86_REG_DS, U.UC_X86_REG_ES):
        uc.reg_write(sr, 0x10)
    rnd = random.Random(7)

    def value():
        k = rnd.randrange(4)
        if k == 0:
            return float(rnd.randrange(-100, 100))
        if k == 1:
            return rnd.uniform(-1000, 1000)
        if k == 2:
            return rnd.uniform(-1, 1)
        return rnd.choice([0.5, 2.0, -3.0, 1e6, 0.0])

    bad = 0
    for k, (name, insn, delta, inexact) in enumerate(cs):
        fails = 0
        for t in range(trials):
            data = bytearray(0x100)
            for i in range(4):
                struct.pack_into('<f', data, 4 * i, value())
            if name.startswith('fi') and 'm16' in name:
                struct.pack_into('<h', data, 0x10, rnd.randrange(-300, 300))
            elif name.startswith('fi'):
                struct.pack_into('<i', data, 0x10, rnd.randrange(-100000, 100000))
            else:
                struct.pack_into('<f', data, 0x10, value())
            struct.pack_into('<d', data, 0x20, value())
            if 'fild m64' in name:
                struct.pack_into('<q', data, 0x20, rnd.randrange(-10 ** 9, 10 ** 9))
                        # 80-bit 1.5 at 0x30
            data[0x30:0x3a] = (0xC000000000000000).to_bytes(8, 'little') + (0x3fff).to_bytes(2, 'little')
            code = funcs[k]
            # Unicorn
            uc.mem_write(DATA, bytes(data))
            at = CODE + 0x100 * k                    # one address per case: Unicorn caches translated code
            uc.mem_write(at, code)
            uc.mem_write(STACK - 0x100, MAGIC.to_bytes(4, 'little'))
            uc.reg_write(U.UC_X86_REG_ESP, STACK - 0x100)
            uc.reg_write(U.UC_X86_REG_EAX, 0)
            uc.emu_start(at, MAGIC, count=1000)
            want = bytes(uc.mem_read(DATA, 0x100))
            # lifted
            ctypes.memmove(ctypes.addressof(mem) + DATA, bytes(data), len(data))
            so.run(k, mem)
            got = bytes(mem.raw[DATA:DATA + 0x100])
            # the status word: condition codes and top only (exception flags are not modelled)
            sw_w, sw_g = struct.unpack_from('<H', want, 0x14)[0] & 0x4700 | 0x3800 & struct.unpack_from('<H', want, 0x14)[0], \
                struct.unpack_from('<H', got, 0x14)[0] & 0x4700 | 0x3800 & struct.unpack_from('<H', got, 0x14)[0]
            ax_w, ax_g = struct.unpack_from('<H', want, 0x18)[0] & 0x4700, struct.unpack_from('<H', got, 0x18)[0] & 0x4700
            if name in ('fsqrt', 'fsin', 'fcos', 'fsincos', 'fptan', 'fpatan', 'fscale', 'f2xm1', 'fyl2x', 'frndint'):
                sw_w, sw_g = sw_w & 0x3800, sw_g & 0x3800   # C0/C2/C3 are undefined after these (Intel SDM)
            same = sw_w == sw_g and ax_w == ax_g and want[:0x14] == got[:0x14] and want[0x1c:0x40] == got[0x1c:0x40]
            # the stored doubles: equal bits, or both NaN (the x87's default NaN is negative, ARM's positive)
            ww, gg = struct.unpack_from('<5d', want, 0x40), struct.unpack_from('<5d', got, 0x40)
            same = same and all(a == b and struct.pack('<d', a) == struct.pack('<d', b) or a != a and b != b for a, b in zip(ww, gg))
            if not same and inexact:
                ww = struct.unpack_from('<5d', want, 0x40)
                gg = struct.unpack_from('<5d', got, 0x40)
                same = all(abs(a - b) <= 1e-12 * max(1, abs(a)) or a != a and b != b for a, b in zip(ww, gg)) and want[:0x14] == got[:0x14]
            if not same:
                fails += 1
                if fails == 1:
                    print('DIFF %-22s in %s' % (name, struct.unpack_from('<4f', data, 0)))
                    print('   want %s sw %04x' % (struct.unpack_from('<5d', want, 0x40), sw_w))
                    print('   got  %s sw %04x' % (struct.unpack_from('<5d', got, 0x40), sw_g))
                    for o in range(0, 0x100):
                        if want[o] != got[o]:
                            print('   byte %02x: %02x vs %02x' % (o, want[o], got[o]))
                            break
        bad += fails > 0
    print('%d forms, %d with differences' % (len(cs), bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
