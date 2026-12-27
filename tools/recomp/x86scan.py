# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""Recursive-descent scan of 32-bit x86 code (LE or PE executables): functions, jump tables, instruction statistics.

Seeds: the entry point; direct call targets; relocated pointers into code that sit in data (function-pointer tables)
or in the operands of decoded instructions (`push offset f`, `mov eax, offset f`). A relocated pointer that lies in the
code section but outside every decoded instruction is data inside code and is not a seed. A seed that is only a pointer
(never called) must decode as plausible code, else it is dropped.

Usage: python3 x86scan.py <exe>
"""
import collections
import struct
import sys

import capstone
from capstone import x86 as X

from le import LE
from pe import PE

GRP_CALL, GRP_RET, GRP_JUMP = capstone.CS_GRP_CALL, capstone.CS_GRP_RET, capstone.CS_GRP_JUMP
# instructions a 1995-2000 compiler never emits in normal code: a pointer-only seed that reaches one is data
IMPLAUSIBLE = {'arpl', 'aaa', 'aas', 'daa', 'das', 'aam', 'aad', 'into', 'hlt', 'int3', 'salc', 'insb', 'insd',
               'outsb', 'outsd', 'icebp', 'fwait', 'lock', 'bound', 'retf', 'ljmp', 'lcall', 'les', 'lds', 'sldt'}


class Image:
    def __init__(self, lo, img, code_ranges, relocs, imports=None, kind='le'):
        self.lo, self.img, self.code, self.relocs = lo, img, code_ranges, set(relocs)
        self.imports = imports or {}
        self.kind = kind
        self.cs = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        self.cs.detail = True
        self._cache = {}

    def in_code(self, a):
        return any(b <= a < e for b, e in self.code)

    def in_image(self, a):
        return self.lo <= a < self.lo + len(self.img)

    def u32(self, a):
        return struct.unpack_from('<I', self.img, a - self.lo)[0]

    def insn(self, a):
        i = self._cache.get(a)
        if i is None:
            try:
                i = next(self.cs.disasm(bytes(self.img[a - self.lo:a - self.lo + 16]), a, 1))
            except StopIteration:
                i = False
            self._cache[a] = i
        return i


def load(path, base=None):
    """(Image, entry). A PE DLL may be relocated to `base`; its exports become extra seeds (im.seeds)."""
    data = open(path, 'rb').read()
    pe_off = struct.unpack_from('<I', data, 0x3c)[0] if len(data) > 0x40 else 0
    if data[pe_off:pe_off + 4] == b'PE\0\0':
        pe = PE(data)
        lo, img, relocs, imports = pe.image(base)
        im = Image(lo, img, pe.code, relocs, imports, 'pe')
        im.seeds = set(a for a in pe.exports.values() if im.in_code(a))
        im.exports = pe.exports
        return im, lo + pe.entry_rva
    le = LE(data)
    lo, img, _ = le.image()
    code = [(o['base'], o['base'] + o['vsize']) for o in le.objects if o['flags'] & 4 and o['flags'] & 0x2000]
    entry = le.objects[le.eip_obj - 1]['base'] + le.eip
    return Image(lo, img, code, le.relocs, None, 'le'), entry


load_le = load


def jump_table(im, i):
    """jmp dword ptr [reg*4 + table], or [reg + table] with the index already scaled (Watcom: jmp cs:[ebx+table]):
    the table's targets (relocated entries pointing into code)."""
    op = i.operands[0]
    if op.type != X.X86_OP_MEM:
        return None
    one_reg = (op.mem.base != 0) != (op.mem.index != 0)
    if not ((op.mem.scale == 4 and op.mem.base == 0 and op.mem.index != 0) or (op.mem.scale == 1 and one_reg)):
        return None
    t, out = op.mem.disp & 0xffffffff, []
    skip = 0                                  # unused low indexes (a table based at index 2): zero, not relocated
    while skip < 8 and t not in im.relocs and im.lo <= t < im.lo + len(im.img) - 4 and im.u32(t) == 0:
        t += 4
        skip += 1
    # an unused index 0 that overlaps the bytes before the table (MSVC 6 memcpy: jmp [ecx*4 + table - 4] with ecx
    # 1..3; one game): not relocated, the next entry is
    if not skip and t not in im.relocs and t + 4 in im.relocs and im.in_code(im.u32(t + 4)):
        t += 4
    while t in im.relocs and im.in_code(im.u32(t)):
        out.append(im.u32(t))
        t += 4
    # a table indexed from its end with a negative index (MSVC 6 memcpy: sub ecx, 4; jb; jmp [ecx*4 + end], ecx -4..-1)
    b = (op.mem.disp & 0xffffffff) - 4
    k = 0
    while not out and k < 4 and op.mem.scale == 4 and b - 4 * k in im.relocs and im.in_code(im.u32(b - 4 * k)):
        k += 1
    if not out and k:
        out = [im.u32(b - 4 * j) for j in range(k)]
    return out or None


def walk(im, f, stats=None, refs=None):
    """Blocks of the function at f. Returns (instruction addresses, jump tables, call targets, ok)."""
    seen, work, jt, calls = set(), [f], {}, set()
    while work:
        a = work.pop()
        while a not in seen:
            i = im.insn(a)
            if not i:
                return seen, jt, calls, False
            seen.add(a)
            m = i.mnemonic.replace('notrack ', '')
            if stats is not None:
                stats[m] += 1
            if refs is not None:
                for k in range(i.size - 3):
                    if a + k in im.relocs:
                        refs.add(a + k)
            g = set(i.groups)
            nxt = a + i.size
            if GRP_CALL in g:
                op = i.operands[0]
                if op.type == X.X86_OP_IMM:
                    calls.add(op.imm)
                a = nxt
                continue
            if GRP_RET in g or m in ('iretd', 'iret', 'hlt', 'ud2'):
                break
            if GRP_JUMP in g or m in ('loop', 'loope', 'loopne', 'jecxz', 'jcxz'):
                op = i.operands[0]
                if op.type == X.X86_OP_IMM:
                    work.append(op.imm)
                    if m == 'jmp':
                        break
                    a = nxt
                    continue
                if m == 'jmp':
                    t = jump_table(im, i)
                    if t:
                        jt[a] = t
                        work.extend(t)
                    break
            a = nxt
    return seen, jt, calls, True


def plausible(im, f):
    if not im.in_code(f):
        return False
    seen, _, _, ok = walk(im, f)
    return ok and all(im.insn(a).mnemonic not in IMPLAUSIBLE for a in seen) and all(im.in_code(a) for a in seen)


def scan(im, entry):
    """Returns (functions, stats, jump tables, instruction count, rejected pointer seeds)."""
    called, ptrs = ({entry} if im.in_code(entry) else set()) | getattr(im, 'seeds', set()), set()
    for r in im.relocs:                       # pointers stored in data
        if not im.in_code(r) and im.in_code(im.u32(r)):
            ptrs.add(im.u32(r))
    funcs, jt, done, rejected = set(), {}, set(), set()
    stats = collections.Counter()
    insns = 0
    while True:
        todo = [f for f in called | ptrs if f not in done]
        if not todo:
            break
        for f in todo:
            done.add(f)
            if f not in called and not plausible(im, f):
                rejected.add(f)
                continue
            refs = set()
            seen, fj, calls, ok = walk(im, f, stats, refs)
            insns += len(seen)
            funcs.add(f)
            jt.update(fj)
            called |= {c for c in calls if im.in_code(c)}
            for r in refs:                    # relocated operands of decoded instructions
                t = im.u32(r)
                if im.in_code(t) and not any(t in v for v in fj.values()):
                    ptrs.add(t)
    return funcs, stats, jt, insns, rejected


def main(argv):
    im, entry = load(argv[1])
    funcs, stats, jt, insns, rejected = scan(im, entry)
    print('%s: functions %d, instructions %d (with overlap), jump tables %d (%d targets), pointer seeds rejected %d' % (
        im.kind, len(funcs), insns, len(jt), sum(len(v) for v in jt.values()), len(rejected)))
    fpu = sum(n for m, n in stats.items() if m.startswith('f'))
    print('x87 instructions %d' % fpu)
    print('top 70:', ' '.join('%s:%d' % kv for kv in stats.most_common(70)))
    rare = sorted((n, m) for m, n in stats.items() if n < 30)
    print('rare:', ' '.join('%s:%d' % (m, n) for n, m in rare))
    if im.imports:
        calls = collections.Counter()
        for a in im.relocs:
            pass
        print('imports: %d' % len(im.imports))


if __name__ == '__main__':
    main(sys.argv)
