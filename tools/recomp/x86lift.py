# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""32-bit x86 to C lifter (own code; capstone decodes). Each guest function becomes `void f_XXXXXXXX(X86 *c)` working on
the guest CPU state (engine/pc/x86/x86.h) and flat guest memory. The guest stack is kept exactly: `call` pushes the real
return address, `ret` pops it, so stack arguments and frames match the original.

Usage: python3 x86lift.py <exe> <out.c> [--hooks <file>] [function addresses in hex ...]   (none = every
function found)

--base <hex>: a DLL that shares the executable's preferred base is lifted relocated to this base (the loader maps it
              there: engine/pc/win32/module.c); its exports are seeds.
--table <name>: the dispatch table is x86_functions_<name> (with x86_function_count_<name>) and no x86_entry: a second
              module linked into the same program (registered with x86_add_functions).

--hooks <file>: game hooks, one per line ('#' starts a comment):
  <addr>                      hook the function at addr: its body is emitted as orig_f_<addr>, and f_<addr> becomes a
                              weak wrapper that calls it. Game code defines a strong f_<addr> (which may call
                              orig_f_<addr>); every direct and indirect call reaches it.
  patch <insn> <old> <new>    in the instruction at address insn, the constant old becomes new (for example a static
                              table moved to a bigger place). The constant must occur in that instruction's C.
  seed <addr>                 lift the function at addr too: code the scan cannot find (reached only through a table of
                              function pointers inside the code section, which the scan reads as data).
"""
import sys

import capstone
from capstone import x86 as X

import x86scan

R32 = ['eax', 'ecx', 'edx', 'ebx', 'esp', 'ebp', 'esi', 'edi']
R16 = ['ax', 'cx', 'dx', 'bx', 'sp', 'bp', 'si', 'di']
R8L = ['al', 'cl', 'dl', 'bl']
R8H = ['ah', 'ch', 'dh', 'bh']
REG = {}
for k, n in enumerate(R32):
    REG[n] = (k, 32)
for k, n in enumerate(R16):
    REG[n] = (k, 16)
for k, n in enumerate(R8L):
    REG[n] = (k, 8)
for k, n in enumerate(R8H):
    REG[n] = (k, 'h')
SREG = {'es': 0, 'cs': 1, 'ss': 2, 'ds': 3, 'fs': 4, 'gs': 5}
UT = {8: 'uint8_t', 16: 'uint16_t', 32: 'uint32_t'}
ST = {8: 'int8_t', 16: 'int16_t', 32: 'int32_t'}
MASK = {8: '0xffu', 16: '0xffffu', 32: '0xffffffffu'}

COND = {
    'o': 'c->of', 'no': '!c->of', 'b': 'c->cf', 'ae': '!c->cf', 'e': 'c->zf', 'ne': '!c->zf',
    'be': '(c->cf | c->zf)', 'a': '!(c->cf | c->zf)', 's': 'c->sf', 'ns': '!c->sf', 'p': 'c->pf', 'np': '!c->pf',
    'l': '(c->sf != c->of)', 'ge': '(c->sf == c->of)', 'le': '(c->zf | (c->sf != c->of))',
    'g': '!(c->zf | (c->sf != c->of))',
}


LOOPS = ('loop', 'loope', 'loopne', 'jecxz')


class Unsupported(Exception):
    pass


class Lifter:
    def __init__(self, im, funcs, jump_tables, hooks=(), patches=None):
        self.im, self.funcs, self.jt = im, funcs, jump_tables
        self.hooks, self.patches, self.patched = set(hooks), patches or {}, set()
        self.cs = im.cs
        self.unhandled = {}
        self.called = set()
        self.extra_targets = set()

    # ---- operands
    def reg(self, name):
        if name not in REG:
            raise Unsupported('register ' + name)
        k, w = REG[name]
        if w == 32:
            return 'c->r[%d]' % k
        if w == 16:
            return '(uint16_t)c->r[%d]' % k
        if w == 8:
            return '(uint8_t)c->r[%d]' % k
        return '(uint8_t)(c->r[%d] >> 8)' % k

    def setreg(self, name, v):
        k, w = REG[name]
        if w == 32:
            return 'c->r[%d] = %s;' % (k, v)
        if w == 16:
            return 'c->r[%d] = (c->r[%d] & 0xffff0000u) | (uint16_t)(%s);' % (k, k, v)
        if w == 8:
            return 'c->r[%d] = (c->r[%d] & 0xffffff00u) | (uint8_t)(%s);' % (k, k, v)
        return 'c->r[%d] = (c->r[%d] & 0xffff00ffu) | ((uint32_t)(uint8_t)(%s) << 8);' % (k, k, v)

    def ea(self, i, op):
        m = op.mem
        parts = []
        if m.segment and self.cs.reg_name(m.segment) in ('fs', 'gs'):
            parts.append('x86_%s_base' % self.cs.reg_name(m.segment))
        if m.base:
            parts.append(self.reg32(m.base))
        if m.index:
            s = self.reg32(m.index)
            parts.append(s if m.scale == 1 else '%s * %du' % (s, m.scale))
        if m.disp or not parts:
            parts.append('0x%xu' % (m.disp & 0xffffffff))
        return '(uint32_t)(%s)' % ' + '.join(parts)

    def reg32(self, rid):
        n = self.cs.reg_name(rid)
        k, w = REG[n]
        if w != 32:
            raise Unsupported('16-bit addressing')
        return 'c->r[%d]' % k

    def rd(self, i, op, size=None):
        size = size or op.size * 8
        if op.type == X.X86_OP_REG:
            n = self.cs.reg_name(op.reg)
            if n in SREG:
                return 'c->seg[%d]' % SREG[n]
            return self.reg(n)
        if op.type == X.X86_OP_IMM:
            return '0x%xu' % (op.imm & ((1 << size) - 1))
        return 'rd%d(%s)' % (size, self.ea(i, op))

    def wr(self, i, op, v):
        if op.type == X.X86_OP_REG:
            n = self.cs.reg_name(op.reg)
            if n in SREG:
                return 'c->seg[%d] = (uint16_t)(%s);' % (SREG[n], v)
            return self.setreg(n, v)
        return 'wr%d(%s, %s);' % (op.size * 8, self.ea(i, op), v)

    # ---- one instruction -> C statements (list of str)
    def insn(self, i, nxt, local):
        m = i.mnemonic.replace('notrack ', '')
        if m.startswith('lock ') and m[5:] in ('inc', 'dec', 'add', 'sub', 'and', 'or', 'xor', 'adc', 'sbb', 'neg', 'not'):
            m = m[5:]                    # one guest thread runs at a time (see xadd): the lock prefix changes nothing
        ops = i.operands
        o = lambda k: ops[k]
        sz = ops[0].size * 8 if ops else 32
        N = sz
        out = []
        e = out.append
        if m in ('mov', 'movzx', 'movsx'):
            v = self.rd(i, o(1))
            if m == 'movsx':
                v = '(uint32_t)(int32_t)(%s)(%s)' % (ST[o(1).size * 8], v)
            e(self.wr(i, o(0), v))
        elif m == 'lea':
            e(self.setreg(self.cs.reg_name(o(0).reg), self.ea(i, o(1))))
        elif m in ('add', 'adc', 'sub', 'sbb', 'cmp'):
            fn = 'add' if m in ('add', 'adc') else 'sub'
            cin = 'c->cf' if m in ('adc', 'sbb') else '0'
            b = self.rd(i, o(1), N)
            if o(1).type == X.X86_OP_IMM:
                b = '0x%xu' % (o(1).imm & ((1 << N) - 1))
            r = '%s%d(c, %s, %s, %s)' % (fn, N, self.rd(i, o(0)), b, cin)
            e(r + ';' if m == 'cmp' else self.wr(i, o(0), r))
        elif m in ('and', 'or', 'xor', 'test'):
            op = {'and': '&', 'test': '&', 'or': '|', 'xor': '^'}[m]
            b = self.rd(i, o(1), N)
            if o(1).type == X.X86_OP_IMM:
                b = '0x%xu' % (o(1).imm & ((1 << N) - 1))
            r = 'logic%d(c, (%s)(%s %s %s))' % (N, UT[N], self.rd(i, o(0)), op, b)
            e(r + ';' if m == 'test' else self.wr(i, o(0), r))
        elif m in ('inc', 'dec', 'neg'):
            e(self.wr(i, o(0), '%s%d(c, %s)' % (m, N, self.rd(i, o(0)))))
        elif m == 'not':
            e(self.wr(i, o(0), '(%s)~%s' % (UT[N], self.rd(i, o(0)))))
        elif m in ('shl', 'sal', 'shr', 'sar', 'rol', 'ror'):
            n = '1' if len(ops) == 1 else self.rd(i, o(1), 8)
            e(self.wr(i, o(0), '%s%d(c, %s, %s)' % ('shl' if m == 'sal' else m, N, self.rd(i, o(0)), n)))
        elif m in ('shld', 'shrd'):
            if N != 32:
                raise Unsupported('16-bit ' + m)
            e(self.wr(i, o(0), '%s32(c, %s, %s, %s)' % (m, self.rd(i, o(0)), self.rd(i, o(1)), self.rd(i, o(2), 8))))
        elif m == 'imul':
            if len(ops) == 1:
                e('imul1_%d(c, %s);' % (N, self.rd(i, o(0))))
            else:
                a, b = (o(0), o(1)) if len(ops) == 2 else (o(1), o(2))
                bv = '0x%xu' % (b.imm & ((1 << N) - 1)) if b.type == X.X86_OP_IMM else self.rd(i, b)
                e(self.wr(i, o(0), 'imul%d(c, %s, %s)' % (N, self.rd(i, a), bv)))
        elif m in ('mul', 'div', 'idiv'):
            e('%s%d(c, %s);' % (m if N == 32 else m + '_', N, self.rd(i, o(0))) if N == 32 else
              '%s_%d(c, %s);' % (m, N, self.rd(i, o(0))))
        elif m == 'cdq':
            e('c->r[EDX] = (uint32_t)((int32_t)c->r[EAX] >> 31);')
        elif m == 'cwde':
            e('c->r[EAX] = (uint32_t)(int32_t)(int16_t)c->r[EAX];')
        elif m == 'cbw':
            e(self.setreg('ax', '(uint16_t)(int16_t)(int8_t)c->r[EAX]'))
        elif m == 'cwd':
            e(self.setreg('dx', '(uint16_t)((int16_t)c->r[EAX] >> 15)'))
        elif m == 'push':
            v = self.rd(i, o(0))
            if o(0).type == X.X86_OP_IMM:
                v = '0x%xu' % (o(0).imm & 0xffffffff)
            if o(0).size == 2 and o(0).type != X.X86_OP_IMM and not (
                    o(0).type == X.X86_OP_REG and self.cs.reg_name(o(0).reg) in SREG):
                e('push16(c, %s);' % v)
            else:
                e('{ uint32_t t = %s; push32(c, t); }' % v)
        elif m == 'pop':
            if o(0).size == 2 and self.cs.reg_name(o(0).reg) not in SREG:
                e('{ uint16_t t = pop16(c); %s }' % self.wr(i, o(0), 't'))
            else:
                e('{ uint32_t t = pop32(c); %s }' % self.wr(i, o(0), 't'))
        elif m == 'xchg':
            a, b = self.rd(i, o(0)), self.rd(i, o(1))
            e('{ %s t = %s; %s %s }' % (UT[N], a, self.wr(i, o(0), b), self.wr(i, o(1), 't')))
        elif m.startswith('set'):
            e(self.wr(i, o(0), COND[m[3:]]))
        elif m == 'leave':
            e('c->r[ESP] = c->r[EBP]; c->r[EBP] = pop32(c);')
        elif m == 'enter':
            if o(1).imm:
                e('x86_unhandled(c, 0x%xu, "enter with nesting"); return;' % i.address)
                return out
            e('push32(c, c->r[EBP]); c->r[EBP] = c->r[ESP]; c->r[ESP] -= 0x%xu;' % (o(0).imm & 0xffff))
        elif m in ('nop',):
            pass
        elif m in ('clc', 'stc', 'cmc', 'cld', 'std'):
            e({'clc': 'c->cf = 0;', 'stc': 'c->cf = 1;', 'cmc': 'c->cf ^= 1;', 'cld': 'c->df = 0;',
               'std': 'c->df = 1;'}[m])
        elif m in ('bt', 'bts', 'btr', 'btc') and o(0).type != X.X86_OP_REG:
            # a bit string in memory: a register bit offset is signed and reaches past the operand (the word at
            # ea + (offset >> log2 N) * N / 8); an immediate one is taken modulo N
            ea = self.ea(i, o(0))
            if o(1).type == X.X86_OP_IMM:
                a, n = ea, '%du' % (o(1).imm & (N - 1))
            else:
                k = self.rd(i, o(1))
                a = '(uint32_t)(%s + (uint32_t)((int%d_t)%s >> %d) * %du)' % (ea, N, k, 5 if N == 32 else 4, N // 8)
                n = '(%s & %du)' % (k, N - 1)
            e('{ uint32_t a = %s; %s v = rd%d(a); c->cf = (v >> %s) & 1;' % (a, UT[N], N, n))
            if m != 'bt':
                op = {'bts': 'v | (1u << %s)', 'btr': 'v & ~(1u << %s)', 'btc': 'v ^ (1u << %s)'}[m]
                e('  wr%d(a, (%s)(%s));' % (N, UT[N], op % n))
            e('}')
        elif m in ('xadd', 'lock xadd'):
            # (one guest thread runs at a time: no atomic needed) dest = dest + src, src = the old dest, flags of the add
            e('{ %s t = %s; %s %s }' % (UT[N], self.rd(i, o(0)),
                                        self.wr(i, o(0), 'add%d(c, t, %s, 0)' % (N, self.rd(i, o(1)))),
                                        self.wr(i, o(1), 't')))
        elif m in ('bt', 'bts', 'btr', 'btc'):
            n = '(%s & %d)' % (self.rd(i, o(1), 8 if o(1).type == X.X86_OP_IMM else N), N - 1)
            a = self.rd(i, o(0))
            e('c->cf = (%s >> %s) & 1;' % (a, n))
            if m != 'bt':
                op = {'bts': '%s | (1u << %s)', 'btr': '%s & ~(1u << %s)', 'btc': '%s ^ (1u << %s)'}[m]
                e(self.wr(i, o(0), op % (a, n)))
        elif m in ('bsf', 'bsr'):
            s = self.rd(i, o(1))
            f = '__builtin_ctz(t)' if m == 'bsf' else '(31 - __builtin_clz(t))'
            e('{ uint32_t t = %s; c->zf = t == 0; if (t) { %s } }' % (s, self.wr(i, o(0), f)))
        elif m == 'xlatb':
            e(self.setreg('al', 'rd8(c->r[EBX] + (uint8_t)c->r[EAX])'))
        elif m == 'lahf':
            e(self.setreg('ah', '(c->sf << 7) | (c->zf << 6) | (c->af << 4) | (c->pf << 2) | 2 | c->cf'))
        elif m == 'sahf':
            e('{ uint8_t t = (uint8_t)(c->r[EAX] >> 8); c->sf = t >> 7 & 1; c->zf = t >> 6 & 1; '
              'c->af = t >> 4 & 1; c->pf = t >> 2 & 1; c->cf = t & 1; }')
        elif m in ('pushal', 'pushad'):
            e('{ uint32_t s = c->r[ESP]; for (int k = 0; k < 8; k++) push32(c, k == ESP ? s : c->r[k]); }')
        elif m in ('popal', 'popad'):
            e('for (int k = 7; k >= 0; k--) { uint32_t t = pop32(c); if (k != ESP) c->r[k] = t; }')
        elif m in ('pushfd', 'pushf'):
            e('push32(c, x86_get_eflags(c));')
        elif m in ('popfd', 'popf'):
            e('x86_set_eflags(c, pop32(c));')
        elif m in ('les', 'lds', 'lfs', 'lgs', 'lss'):
            a = self.ea(i, o(1))
            e('{ uint32_t a = %s; c->seg[%d] = rd16(a + 4); %s }' % (
                a, SREG[m[1:]], self.setreg(self.cs.reg_name(o(0).reg), 'rd32(a)')))
        elif m == 'int':
            e('x86_int(c, 0x%x);' % o(0).imm)
        elif m == 'in':
            port = self.rd(i, o(1), 16)
            e(self.wr(i, o(0), 'x86_in(c, %s, %d)' % (port, N)))
        elif m == 'out':
            N2 = o(1).size * 8
            e('x86_out(c, %s, %s, %d);' % (self.rd(i, o(0), 16), self.rd(i, o(1)), N2))
        elif m == 'rdtsc':
            e('x86_rdtsc(c);')
        elif m == 'cpuid':
            e('x86_cpuid(c);')
        elif m == 'cli':
            e('x86_cli(c);')
        elif m == 'sti':
            e('x86_sti(c);')
        elif m.split()[-1][:-1] in ('movs', 'stos', 'lods', 'scas', 'cmps') and m.split()[-1][-1] in 'bwd':
            e(self.string(m, i))
        elif m in ('rcl', 'rcr'):
            n = '1' if len(ops) == 1 else self.rd(i, o(1), 8)
            e(self.wr(i, o(0), '%s%d(c, %s, %s)' % (m, N, self.rd(i, o(0)), n)))
        elif m == 'bswap':
            e(self.wr(i, o(0), 'bswap32(%s)' % self.rd(i, o(0))))
        elif m.startswith('cmov'):
            e('if (%s) { %s }' % (COND[m[4:]], self.wr(i, o(0), self.rd(i, o(1)))))
        elif m in ('wait', 'fwait'):
            pass
        elif m.startswith('f'):
            out.extend(self.fpu(i, m, ops))
        else:
            e('x86_unhandled(c, 0x%xu, "%s"); return;' % (i.address, m))
            self.unhandled[m] = self.unhandled.get(m, 0) + 1
        return out

    def fpu(self, i, m, ops):
        def st(op):
            n = self.cs.reg_name(op.reg)
            return 'ST(%s)' % (n[3] if n != 'st(0)' and n.startswith('st(') else '0')
        def mem(op):
            return self.ea(i, op)
        isreg = lambda op: op.type == X.X86_OP_REG
        e = []
        ar = {'add': '+', 'sub': '-', 'subr': '-r', 'mul': '*', 'div': '/', 'divr': '/r'}
        base = m[1:]
        popn = 0
        if m in ('fld', 'fild'):
            op = ops[0]
            if isreg(op):
                e.append('{ double t = %s; fpush(c, t); }' % st(op))
            elif m == 'fild':
                v = {2: '(int16_t)rd16(%s)', 4: '(int32_t)rd32(%s)', 8: '(int64_t)(rd32(%s) | (uint64_t)rd32(%s + 4) << 32)'}[op.size]
                a = mem(op)
                e.append('fpush(c, (double)%s);' % (v % ((a, a) if op.size == 8 else (a,))))
            else:
                e.append('fpush(c, %s(%s));' % ({4: 'rdf32', 8: 'rdf64', 10: 'rdf80'}[op.size], mem(op)))
        elif m in ('fld1', 'fldz', 'fldpi', 'fldl2e', 'fldln2', 'fldlg2', 'fldl2t'):
            e.append('fpush(c, %s);' % {'fld1': '1.0', 'fldz': '0.0', 'fldpi': 'M_PI', 'fldl2e': 'M_LOG2E',
                                        'fldln2': 'M_LN2', 'fldlg2': '0.30102999566398119521',
                                        'fldl2t': '3.32192809488736234787'}[m])
        elif m in ('fst', 'fstp'):
            op = ops[0]
            if isreg(op):
                e.append('%s = ST(0);' % st(op))
            else:
                e.append('%s(%s, ST(0));' % ({4: 'wrf32', 8: 'wrf64', 10: 'wrf80'}[op.size], mem(op)))
            popn = m == 'fstp'
        elif m in ('fist', 'fistp', 'fisttp'):
            op = ops[0]
            v = 'fround(c, ST(0))' if m != 'fisttp' else '(int64_t)trunc(ST(0))'
            a = mem(op)
            # out of range (or NaN): the x87 stores the "integer indefinite" (the most negative value)
            if op.size == 2:
                e.append('{ double t = ST(0); int64_t r = %s; wr16(%s, t == t && r >= -32768 && r <= 32767 ? (uint16_t)r : 0x8000u); }' % (v, a))
            elif op.size == 4:
                e.append('{ double t = ST(0); int64_t r = fint_ok(t, 33) ? %s : INT64_MIN; wr32(%s, r >= INT32_MIN && r <= INT32_MAX ? (uint32_t)r : 0x80000000u); }' % (v, a))
            else:
                e.append('{ int64_t t = fint_ok(ST(0), 64) ? %s : INT64_MIN; wr32(%s, (uint32_t)t); wr32(%s + 4, (uint32_t)((uint64_t)t >> 32)); }' % (v, a, a))
            popn = m != 'fist'
        elif (base.rstrip('p') in ar and all(isreg(op) for op in ops) and len(i.bytes) >= 2
              and i.bytes[-2] in (0xd8, 0xdc, 0xde) and i.bytes[-1] >= 0xc0):
            # register forms, from the opcode bytes (Intel SDM): D8 /r: ST(0) = ST(0) op ST(i); DC /r and DE /r (pop):
            # ST(i) = ST(i) op ST(0), where E0+i is the reversed subtract and E8+i the plain one (F0/F8: divide)
            b0, b1 = i.bytes[-2], i.bytes[-1]
            k, r = b1 & 7, (b1 >> 3) & 7
            sk = 'ST(%d)' % k if k else 'ST(0)'
            if b0 == 0xd8:
                dst, src, op_ = 'ST(0)', sk, {0: '+', 1: '*', 4: '-', 5: '-r', 6: '/', 7: '/r'}[r]
            else:
                dst, src, op_ = sk, 'ST(0)', {0: '+', 1: '*', 4: '-r', 5: '-', 6: '/r', 7: '/'}[r]
            if op_.endswith('r'):
                e.append('%s = %s %s %s;' % (dst, src, op_[0], dst))
            else:
                e.append('%s = %s %s %s;' % (dst, dst, op_, src))
            popn = b0 == 0xde
        elif base.rstrip('p') in ar or (m.startswith('fi') and m[2:] in ar):
            intop = m.startswith('fi') and m[2:] in ar
            k = m[2:] if intop else base.rstrip('p') if base.endswith('p') and base.rstrip('p') in ar else base
            if k not in ar:
                k = base
            p = m.endswith('p') and not intop and k + 'p' == base
            op_ = ar[k]
            def apply(dst, src):
                if op_.endswith('r'):
                    return '%s = %s %s %s;' % (dst, src, op_[0], dst)
                return '%s = %s %s %s;' % (dst, dst, op_, src)
            if intop:
                op = ops[0]
                v = {2: '(double)(int16_t)rd16(%s)', 4: '(double)(int32_t)rd32(%s)'}[op.size] % mem(op)
                e.append(apply('ST(0)', v))
            elif len(ops) == 1 and not isreg(ops[0]):
                op = ops[0]
                e.append(apply('ST(0)', '%s(%s)' % ({4: 'rdf32', 8: 'rdf64'}[op.size], mem(op))))
            elif len(ops) == 2:
                e.append(apply(st(ops[0]), st(ops[1])))
            elif len(ops) == 1:
                e.append(apply(st(ops[0]), 'ST(0)'))
            else:
                e.append(apply('ST(1)', 'ST(0)'))
            popn = p
        elif m in ('fcom', 'fcomp', 'fcompp', 'fucom', 'fucomp', 'fucompp', 'ficom', 'ficomp', 'ftst'):
            if m == 'ftst':
                src = '0.0'
            elif not ops:
                src = 'ST(1)'
            elif isreg(ops[0]):
                src = st(ops[-1])
            elif m.startswith('fi'):
                src = {2: '(double)(int16_t)rd16(%s)', 4: '(double)(int32_t)rd32(%s)'}[ops[0].size] % mem(ops[0])
            else:
                src = '%s(%s)' % ({4: 'rdf32', 8: 'rdf64'}[ops[0].size], mem(ops[0]))
            e.append('fcmp(c, ST(0), %s);' % src)
            popn = 2 if m.endswith('pp') else 1 if m.endswith('p') else 0
        elif m == 'fxam':
            e.append('fxam(c);')
        elif m in ('fnstsw', 'fstsw'):
            op = ops[0]
            e.append(self.setreg('ax', 'fstsw(c)') if isreg(op) else 'wr16(%s, fstsw(c));' % mem(op))
        elif m in ('fnstcw', 'fstcw'):
            e.append('wr16(%s, c->fcw);' % mem(ops[0]))
        elif m == 'fldcw':
            e.append('c->fcw = rd16(%s);' % mem(ops[0]))
        elif m in ('fninit', 'finit'):
            e.append('finit(c);')
        elif m in ('fnclex', 'fclex'):
            e.append('c->fsw &= 0x7f00;')
        elif m == 'fchs':
            e.append('ST(0) = -ST(0);')
        elif m == 'fabs':
            e.append('ST(0) = fabs(ST(0));')
        elif m == 'fsqrt':
            e.append('ST(0) = sqrt(ST(0));')
        elif m == 'frndint':
            e.append('ST(0) = frint(c, ST(0));')
        elif m == 'fxch':
            # from the opcode (D9 C8+i): capstone's operand list for this form is not reliable
            k = i.bytes[-1] & 7 if len(i.bytes) >= 2 and i.bytes[-2] == 0xd9 and i.bytes[-1] & 0xf8 == 0xc8 else 1
            r = 'ST(%d)' % k
            e.append('{ double t = ST(0); ST(0) = %s; %s = t; }' % (r, r))
        elif m in ('fsin', 'fcos', 'fsincos', 'fptan', 'fpatan', 'fscale', 'f2xm1', 'fyl2x', 'fprem', 'fxtract'):
            e.append({'fsin': 'ST(0) = sin(ST(0));', 'fcos': 'ST(0) = cos(ST(0));',
                      'fsincos': '{ double x = ST(0); ST(0) = sin(x); fpush(c, cos(x)); }',
                      'fptan': 'ST(0) = tan(ST(0)); fpush(c, 1.0);',
                      'fpatan': 'ST(1) = atan2(ST(1), ST(0)); fpop(c);',
                      'fscale': 'ST(0) = ldexp(ST(0), (int)trunc(ST(1)));',
                      'f2xm1': 'ST(0) = exp2(ST(0)) - 1.0;',
                      'fyl2x': 'ST(1) = ST(1) * log2(ST(0)); fpop(c);',
                      'fprem': 'ST(0) = fmod(ST(0), ST(1)); c->fsw &= ~0x400;',
                      'fxtract': '{ int ex; double f = frexp(ST(0), &ex); ST(0) = ex - 1; fpush(c, f * 2); }'}[m])
        elif m == 'ffree':
            pass
        else:
            e.append('x86_unhandled(c, 0x%xu, "%s"); return;' % (i.address, m))
            self.unhandled[m] = self.unhandled.get(m, 0) + 1
        for _ in range(int(popn)):
            e.append('fpop(c);')
        return e

    def string(self, m, i):
        parts = m.split()
        op, s = parts[-1][:-1], parts[-1][-1]
        # the repeat prefix from the bytes: capstone drops F2 before movsd/cmpsd (it reads it as the SSE2 form). On
        # movs/stos/lods F2 repeats like F3 (Watcom emits 'repne movsd'); on scas/cmps F3 is repe and F2 repne.
        rep = None
        for b in i.bytes:
            if b == 0xf3:
                rep = 'repe'
            elif b == 0xf2:
                rep = 'repne'
            elif b not in (0xf0, 0x2e, 0x36, 0x3e, 0x26, 0x64, 0x65, 0x66, 0x67):
                break
        n = {'b': 8, 'w': 16, 'd': 32}[s]
        k = n // 8
        step = '(c->df ? -%d : %d)' % (k, k)
        body = {
            'movs': 'wr%d(c->r[EDI], rd%d(c->r[ESI])); c->r[ESI] += %s; c->r[EDI] += %s;' % (n, n, step, step),
            'stos': 'wr%d(c->r[EDI], (%s)c->r[EAX]); c->r[EDI] += %s;' % (n, UT[n], step),
            'lods': '%s c->r[ESI] += %s;' % (self.setreg({8: 'al', 16: 'ax', 32: 'eax'}[n],
                                                          'rd%d(c->r[ESI])' % n), step),
            'scas': 'sub%d(c, (%s)c->r[EAX], rd%d(c->r[EDI]), 0); c->r[EDI] += %s;' % (n, UT[n], n, step),
            'cmps': 'sub%d(c, rd%d(c->r[ESI]), rd%d(c->r[EDI]), 0); c->r[ESI] += %s; c->r[EDI] += %s;' % (
                n, n, n, step, step),
        }[op]
        if not rep:
            return body
        if op in ('scas', 'cmps'):
            stop = 'if (!c->zf) break;' if rep == 'repe' else 'if (c->zf) break;'
        else:
            stop = ''
        return 'while (c->r[ECX]) { %s c->r[ECX]--; %s }' % (body, stop)

    # ---- one function
    def function(self, f):
        im = self.im
        body, todo, seen = {}, [f], set()
        targets = {f}
        while todo:
            a = todo.pop()
            while a not in seen:
                seen.add(a)
                i = im.insn(a)
                if not i:
                    raise Unsupported('undecodable at %08x' % a)
                body[a] = i
                g = set(i.groups)
                m = i.mnemonic.replace('notrack ', '')
                nxt = a + i.size
                if capstone.CS_GRP_RET in g or m in ('iretd', 'hlt'):
                    break
                if (capstone.CS_GRP_JUMP in g or m in LOOPS) and capstone.CS_GRP_CALL not in g:
                    op = i.operands[0]
                    if op.type == X.X86_OP_IMM:
                        t = op.imm
                        if t not in self.funcs or t == f:
                            targets.add(t)
                            todo.append(t)
                    elif a in self.jt:
                        for t in self.jt[a]:
                            targets.add(t)
                            todo.append(t)
                    if m == 'jmp':
                        break
                a = nxt
        lines = ['void %sf_%08x(X86 *c) {' % ('orig_' if f in self.hooks else '', f)]
        addrs = sorted(body)
        if addrs[0] != f:
            lines.append('    goto L_%08x;' % f)
        for n, a in enumerate(addrs):
            i = body[a]
            nxt = a + i.size
            if a in targets:
                lines.append('L_%08x:' % a)
            lines.append('    /* %08x %s %s */' % (a, i.mnemonic, i.op_str))
            m = i.mnemonic.replace('notrack ', '')
            g = set(i.groups)
            if any(op.type == X.X86_OP_MEM and op.size == 6 for op in i.operands):
                # a far pointer (m16:32): not in a flat Win32 program's code; data decoded as code stops here
                lines.append('    x86_unhandled(c, 0x%xu, "far %s"); return;' % (a, m))
                self.unhandled['far ' + m] = self.unhandled.get('far ' + m, 0) + 1
                continue
            if capstone.CS_GRP_CALL in g:
                op = i.operands[0]
                if op.type == X.X86_OP_IMM and self.im.in_code(op.imm):
                    lines.append('    push32(c, 0x%xu);' % nxt)
                    lines.append('    f_%08x(c);' % op.imm)
                    self.called.add(op.imm)
                elif op.type == X.X86_OP_IMM:
                    lines.append('    push32(c, 0x%xu);' % nxt)
                    lines.append('    x86_call_indirect(c, 0x%xu);' % (op.imm & 0xffffffff))
                else:
                    # the target is read before the return address is pushed (call [esp+n], call esp-relative)
                    lines.append('    { uint32_t t = %s; push32(c, 0x%xu); x86_call_indirect(c, t); }'
                                 % (self.rd(i, op), nxt))
            elif capstone.CS_GRP_RET in g:
                k = i.operands[0].imm if i.operands else 0
                lines.append('    pop32(c);%s return;' % (' c->r[ESP] += %du;' % k if k else ''))
                continue
            elif m == 'iretd':
                lines.append('    pop32(c); c->seg[1] = (uint16_t)pop32(c); x86_set_eflags(c, pop32(c)); return;')
                continue
            elif capstone.CS_GRP_JUMP in g or m in LOOPS:
                op = i.operands[0]
                if op.type == X.X86_OP_IMM:
                    t = op.imm
                    if t in targets:
                        go = ('{ X86_POLL(c); goto L_%08x; }' % t) if t <= a else 'goto L_%08x;' % t
                    elif self.im.in_code(t):
                        go = '{ f_%08x(c); return; }' % t
                        self.called.add(t)
                    else:
                        go = '{ x86_call_indirect(c, 0x%xu); return; }' % t
                    if m == 'jmp':
                        lines.append('    ' + go)
                        continue
                    if m == 'jecxz':
                        cond = 'c->r[ECX] == 0'
                    elif m in ('loop', 'loope', 'loopne'):
                        cond = {'loop': '--c->r[ECX] != 0', 'loope': '--c->r[ECX] != 0 && c->zf',
                                'loopne': '--c->r[ECX] != 0 && !c->zf'}[m]
                    else:
                        cond = COND[m[1:]]
                    lines.append('    if (%s) %s' % (cond, go))
                else:
                    t = self.rd(i, op)
                    if a in self.jt:
                        cases = ' '.join('case 0x%xu: goto L_%08x;' % (x, x) for x in sorted(set(self.jt[a])))
                        lines.append('    switch (%s) { %s default: x86_unhandled(c, 0x%xu, "jump table"); return; }'
                                     % (t, cases, a))
                    else:
                        lines.append('    { uint32_t t = %s; x86_lookup(t)(c); return; }' % t)
                    continue
            else:
                for s in self.insn(i, nxt, None):
                    lines.append('    ' + s)
            if n + 1 == len(addrs) or addrs[n + 1] != nxt:
                lines.append('    %s' % ('goto L_%08x;' % nxt if nxt in targets else 'f_%08x(c); return;' % nxt))
                if nxt not in targets:
                    self.extra_targets.add(nxt)
        lines.append('}')
        self.apply_patches(lines, body)
        if f in self.hooks:
            lines.append('__attribute__((weak)) void f_%08x(X86 *c) { orig_f_%08x(c); }' % (f, f))
        return '\n'.join(lines)

    def apply_patches(self, lines, body):
        """replace a constant in the C of a patched instruction (the lines after its comment, up to the next one)"""
        for a in sorted(set(body) & set(self.patches)):
            old, new = self.patches[a]
            start = lines.index('    /* %08x %s %s */' % (a, body[a].mnemonic, body[a].op_str)) + 1
            end = start
            while end < len(lines) and not lines[end].startswith('    /* ') and not lines[end].startswith('L_'):
                end += 1
            lit, rep = '0x%xu' % old, '0x%xu' % new
            hits = sum(lines[k].count(lit) for k in range(start, end))
            if hits != 1:
                raise SystemExit('patch %08x: constant %s found %d times in %r' % (a, lit, hits, lines[start:end]))
            for k in range(start, end):
                lines[k] = lines[k].replace(lit, rep)
            self.patched.add(a)


HEADER = '/* generated by tools/recomp/x86lift.py: do not edit or commit */\n#include "x86_rt.h"\n#include "x87.h"\n'


def read_hooks(path):
    hooks, patches = [], {}
    for line in open(path):
        w = line.split('#')[0].split()
        if not w:
            continue
        if w[0] == 'patch' and len(w) == 4:
            patches[int(w[1], 16)] = (int(w[2], 16), int(w[3], 16))
        elif w[0] == 'seed' and len(w) == 2:
            patches.setdefault('seeds', []).append(int(w[1], 16))
        elif len(w) == 1:
            hooks.append(int(w[0], 16))
        else:
            raise SystemExit('%s: cannot read %r' % (path, line))
    return hooks, patches


def main(argv):
    hooks, patches = [], {}
    if '--hooks' in argv:
        k = argv.index('--hooks')
        hooks, patches = read_hooks(argv[k + 1])
        argv = argv[:k] + argv[k + 2:]
    base, table = None, None
    if '--base' in argv:
        k = argv.index('--base')
        base = int(argv[k + 1], 16)
        argv = argv[:k] + argv[k + 2:]
    if '--table' in argv:
        k = argv.index('--table')
        table = argv[k + 1]
        argv = argv[:k] + argv[k + 2:]
    seeds = patches.pop('seeds', [])
    im, entry = x86scan.load(argv[1], base)
    im.seeds = getattr(im, 'seeds', set()) | set(seeds)
    funcs, _, jt, _, _ = x86scan.scan(im, entry)
    want = [int(a, 16) for a in argv[3:]] or sorted(funcs)
    lf = Lifter(im, funcs, jt, hooks, patches)
    out, bad = [HEADER], {}
    protos, tried = [], set()
    queue = list(want)
    while queue:                       # fall-through and call targets outside the scan are lifted too (fixpoint)
        for f in queue:
            tried.add(f)
            try:
                out.append(lf.function(f))
                protos.append('void f_%08x(X86 *c);' % f)
            except Unsupported as ex:
                bad[str(ex)] = bad.get(str(ex), 0) + 1
        queue = sorted((lf.called | lf.extra_targets) - tried) if not argv[3:] else []
    missing = (lf.called | lf.extra_targets) - set(int(p[7:15], 16) for p in protos)
    decl = '\n'.join('void f_%08x(X86 *c);' % a for a in sorted(set(want) | lf.extra_targets | set(funcs) | lf.called))
    # functions referenced but not lifted (fall-through past a body, calls into undecoded code): runtime stops
    stubs = ['void f_%08x(X86 *c) { x86_unhandled(c, 0x%08xu, "not lifted"); }' % (a, a) for a in sorted(missing)]
    out.extend(stubs)
    lifted = set(int(p[7:15], 16) for p in protos)
    if set(hooks) - lifted or set(patches) - lf.patched:
        raise SystemExit('hooks not lifted: %s; patches not applied: %s' % (
            sorted('%08x' % a for a in set(hooks) - lifted), sorted('%08x' % a for a in set(patches) - lf.patched)))
    decl += ''.join('\nvoid orig_f_%08x(X86 *c);' % a for a in sorted(hooks))
    open(argv[2].replace('.c', '_funcs.h'), 'w').write(decl + '\n')
    per = 150
    bodies = out[1:]
    for k in range(0, len(bodies), per):
        open(argv[2].replace('.c', '_%02d.c' % (k // per)), 'w').write(
            HEADER + '#include "%s"\n\n' % argv[2].split('/')[-1].replace('.c', '_funcs.h') +
            '\n\n'.join(bodies[k:k + per]) + '\n')
    # the dispatch table for indirect calls: every lifted function by guest address
    tab = ['/* generated by tools/recomp/x86lift.py */', '#include "x86.h"', '#include "%s"' % argv[2].split('/')[-1].replace('.c', '_funcs.h'),
           'const struct x86_fn_entry x86_functions%s[] = {' % ('_' + table if table else '')]
    tab += ['    {0x%08xu, f_%08x},' % (f, f) for f in sorted(int(p[7:15], 16) for p in protos)]
    if table:
        tab += ['};', 'const unsigned x86_function_count_%s = %d;' % (table, len(protos))]
    else:
        tab += ['};', 'const unsigned x86_function_count = %d;' % len(protos), 'const uint32_t x86_entry = 0x%08xu;' % entry]
    open(argv[2].replace('.c', '_table.c'), 'w').write('\n'.join(tab) + '\n')
    print('lifted %d of %d functions; not lifted: %s; runtime stops: %s' % (len(protos), len(want), bad, lf.unhandled),
          file=sys.stderr)


if __name__ == '__main__':
    main(sys.argv)
